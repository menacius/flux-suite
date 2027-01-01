#include "player.h"

#include "engine/media/media-clock.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace flux::vision {

using namespace broadcaster::engine;
using broadcaster::media::now_seconds;

Player::Player(std::shared_ptr<D3D12Context> context, std::shared_ptr<AudioCache> sounds,
               std::shared_ptr<TitlePictures> titles, AudioMix::TitleSound titleSound)
    : m_context(std::move(context)), m_renderer(std::make_unique<Renderer>(m_context)), m_mix(std::move(sounds))
{
    m_renderer->setTitles(std::move(titles));
    m_mix.setTitleSound(std::move(titleSound));
    m_context->device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_readFence));
    m_views[Program].on = true;
    m_thread = std::thread([this] { run(); });
}

Player::~Player()
{
    m_out.stop();
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_thread.join();
    m_context->waitForGpu();
}

/* ---- what is shown ---- */

void Player::setProject(const Project &project)
{
    {
        std::lock_guard lock(m_mutex);
        m_project = project;
        m_views[Program].id = project.current;
        for (View &view : m_views)
            view.dirty = true;
    }
    {
        std::lock_guard lock(m_soundMutex);
        m_soundProject = project;
    }
    m_wake.notify_all();
}

void Player::setSource(const QString &media)
{
    std::lock_guard lock(m_mutex);
    View &view = m_views[Source];
    view.id = media;
    view.on = !media.isEmpty();
    view.dirty = true;
    m_wake.notify_all();
}

void Player::setCameras(const QString &media)
{
    std::lock_guard lock(m_mutex);
    View &view = m_views[Cameras];
    if (view.id == media)
        return;
    view.id = media;
    view.on = !media.isEmpty();
    view.dirty = true;
    m_wake.notify_all();
}

void Player::setCamerasClock(double offset, double rate)
{
    std::lock_guard lock(m_mutex);
    m_camerasFollow = true;
    m_camerasOffset = offset;
    m_camerasRate = rate;
}

void Player::setSize(Monitor monitor, int width, int height)
{
    std::lock_guard lock(m_mutex);
    View &view = m_views[monitor];
    width = std::clamp(width, 16, 8192);
    height = std::clamp(height, 16, 8192);
    if (view.width == width && view.height == height)
        return;
    view.width = width;
    view.height = height;
    view.dirty = true;
    m_wake.notify_all();
}

void Player::refresh()
{
    std::lock_guard lock(m_mutex);
    for (View &view : m_views)
        view.dirty = true;
    m_wake.notify_all();
}

void Player::seek(Monitor monitor, double seconds)
{
    const bool was = m_playing && m_playingMonitor == monitor;
    const double speed = m_speed, begin = m_begin, end = m_end;
    const bool loop = m_loop;
    if (was)
        pause();
    {
        std::lock_guard lock(m_mutex);
        View &view = m_views[monitor];
        view.seconds = std::max(0.0, seconds);
        view.dirty = true;
        m_lastSeek = now_seconds();
    }
    m_wake.notify_all();
    if (was)
        play(monitor, speed, begin, end, loop);
}

void Player::seekCameras(double seconds)
{
    std::lock_guard lock(m_mutex);
    View &view = m_views[Cameras];
    if (view.seconds == seconds)
        return;
    view.seconds = seconds;
    view.dirty = true;
    m_wake.notify_all();
}

/* ---- playing ---- */

void Player::play(Monitor monitor, double speed, double begin, double end, bool loop)
{
    if (m_playing)
        pause();
    double from;
    {
        std::lock_guard lock(m_mutex);
        from = m_views[monitor].seconds;
        m_playingMonitor = monitor;
        m_speed = speed;
        m_from = from;
        m_begin = begin;
        m_end = end;
        m_loop = loop;
        m_dropped = 0;
        m_drawTime = 0;
    }
    {
        std::lock_guard lock(m_soundMutex);
        m_cursor = from * kSampleRate;
        m_pulled = 0;
        m_peaks.clear();
        m_blip = -1;
        m_mix.reset();
    }
    m_playing = true;
    m_out.start([this](float *out, int frames) { pull(out, frames); });
    m_wake.notify_all();
}

void Player::pause()
{
    if (!m_playing) {
        m_out.stop();
        return;
    }
    {
        std::lock_guard lock(m_mutex);
        View &view = m_views[m_playingMonitor];
        view.seconds = positionLocked();
        view.dirty = true;
        m_playing = false;
        m_lastSeek = now_seconds();
    }
    m_out.stop();
    {
        std::lock_guard lock(m_soundMutex);
        m_peaks.clear();
    }
    m_wake.notify_all();
}

/* m_mutex held. */
double Player::positionLocked() const
{
    double at = m_from + m_out.played() * m_speed;
    if (m_loop && m_end > m_begin && at >= m_end)
        return m_begin + std::fmod(at - m_begin, m_end - m_begin);
    return std::clamp(at, std::min(m_begin, m_from), std::max(m_end, m_from));
}

double Player::position(Monitor monitor) const
{
    std::lock_guard lock(m_mutex);
    return m_playing && m_playingMonitor == monitor ? positionLocked() : m_views[monitor].seconds;
}

void Player::blip(Monitor monitor, double seconds)
{
    if (m_playing)
        return;
    {
        std::lock_guard lock(m_soundMutex);
        m_cursor = seconds * kSampleRate;
        m_blip = kSampleRate / 14;
        m_pulled = 0;
        m_peaks.clear();
    }
    {
        std::lock_guard lock(m_mutex);
        m_playingMonitor = monitor;
        m_speed = 1;
        m_loop = false;
    }
    m_out.start([this](float *out, int frames) { pull(out, frames); });
}

void Player::pull(float *out, int frames)
{
    Monitor monitor;
    double speed, begin, end;
    bool loop;
    QString id;
    {
        std::lock_guard lock(m_mutex);
        monitor = m_playingMonitor;
        speed = m_speed;
        begin = m_begin;
        end = m_end;
        loop = m_loop;
        id = m_views[monitor].id;
    }
    std::lock_guard lock(m_soundMutex);
    const bool blip = m_blip >= 0;
    if (blip && m_blip == 0) {
        std::fill_n(out, frames * 2, 0.0f);
        return;
    }
    const auto take = [&](double from, int count, float *to) {
        if (monitor == Source)
            m_mix.mixMedia(m_soundProject, id, from / kSampleRate, count, to, false);
        else
            m_mix.mix(m_soundProject, id, std::int64_t(std::llround(from)), count, to, false);
    };
    if (speed == 1) {
        int done = 0;
        while (done < frames) {
            int count = frames - done;
            if (loop && !blip) {
                const double left = end * kSampleRate - m_cursor;
                if (left < 1)
                    m_cursor = begin * kSampleRate;
                else
                    count = int(std::min<double>(count, std::ceil(left)));
            }
            take(m_cursor, count, out + done * 2);
            m_cursor += count;
            done += count;
        }
    } else {
        /* Faster, slower or backwards: as a tape. */
        const double step = std::abs(speed), span = frames * step;
        const int count = int(std::ceil(span)) + 2;
        const double first = std::floor(speed > 0 ? m_cursor : m_cursor - span);
        m_scratch.resize(std::size_t(count) * 2);
        take(first, count, m_scratch.data());
        for (int i = 0; i < frames; ++i) {
            const double at = std::clamp(m_cursor + (speed > 0 ? i : -i - 1) * step - first, 0.0, count - 1.001);
            const int k = int(at);
            const float t = float(at - k);
            for (int c = 0; c < 2; ++c)
                out[i * 2 + c] = (m_scratch[std::size_t(k) * 2 + c] * (1 - t) + m_scratch[std::size_t(k + 1) * 2 + c] * t) *
                                 (step > 4 ? 0.4f : 1.0f);
        }
        m_cursor += speed * frames;
    }
    if (blip) {
        /* In and out without a click. */
        const int whole = kSampleRate / 14;
        for (int i = 0; i < frames; ++i) {
            const int left = std::max(0, m_blip - i), gone = whole - left;
            const float gain = std::min(1.0f, std::min(left, gone) / 300.0f);
            out[i * 2] *= gain;
            out[i * 2 + 1] *= gain;
        }
        m_blip = std::max(0, m_blip - frames);
    }
    m_pulled += double(frames) / kSampleRate;
    m_peaks.emplace_back(m_pulled, m_mix.peaks());
    if (m_peaks.size() > 100)
        m_peaks.pop_front();
}

std::map<qint64, AudioMix::Peak> Player::peaks()
{
    const double at = m_out.played();
    std::map<qint64, AudioMix::Peak> loudest;
    std::lock_guard lock(m_soundMutex);
    while (!m_peaks.empty() && m_peaks.front().first <= at + 0.01) {
        for (const auto &[track, peak] : m_peaks.front().second) {
            auto &of = loudest[track];
            of.left = std::max(of.left, peak.left);
            of.right = std::max(of.right, peak.right);
        }
        m_peaks.pop_front();
    }
    return loudest;
}

/* ---- stills ---- */

void Player::still(Shot shot, std::function<void(QImage)> done, bool soon)
{
    std::lock_guard lock(m_mutex);
    if (soon)
        m_jobs.push_front({std::move(shot), std::move(done)});
    else
        m_jobs.push_back({std::move(shot), std::move(done)});
    m_wake.notify_all();
}

void Player::setLook(std::function<void(QImage)> look)
{
    std::lock_guard lock(m_mutex);
    m_look = std::move(look);
    if (m_look)
        m_views[Program].dirty = true;
    m_wake.notify_all();
}

void Player::setProxies(bool on)
{
    std::lock_guard lock(m_mutex);
    if (m_proxies == on)
        return;
    m_proxies = on;
    for (View &view : m_views)
        view.dirty = true;
    m_wake.notify_all();
}

void Player::clearStills()
{
    std::deque<Job> dropped;
    std::lock_guard lock(m_mutex);
    dropped.swap(m_jobs);
}

QStringList Player::problems() const
{
    std::lock_guard lock(m_mutex);
    return m_problems;
}

/* ---- the interface's reads ---- */

Player::Picture Player::acquire(Monitor monitor)
{
    std::lock_guard lock(m_mutex);
    Ring &ring = m_rings[monitor];
    if (ring.latest < 0 || !m_views[monitor].on)
        return {};
    ring.held[std::size_t(ring.latest)] = true;
    return {ring.textures[std::size_t(ring.latest)].Get(), ring.latest, ring.fence, ring.generation, ring.width, ring.height};
}

std::array<ComPtr<ID3D12Resource>, Player::kSlots> Player::textures(Monitor monitor, std::uint64_t *generation)
{
    std::lock_guard lock(m_mutex);
    *generation = m_rings[monitor].generation;
    return m_rings[monitor].textures;
}

void Player::endReads(Monitor monitor, ID3D12CommandQueue *queue)
{
    std::lock_guard lock(m_mutex);
    bool any = false;
    Ring &ring = m_rings[monitor];
    for (int i = 0; i < kSlots; ++i)
        if (ring.held[std::size_t(i)]) {
            any = true;
            ring.held[std::size_t(i)] = false;
            ring.read[std::size_t(i)] = m_readValue + 1;
        }
    if (any)
        queue->Signal(m_readFence.Get(), ++m_readValue);
}

/* ---- the drawing thread ---- */

/* m_mutex held. */
bool Player::shotOf(Monitor monitor, double seconds, bool exact, Shot &shot)
{
    const View &view = m_views[monitor];
    if (!view.on)
        return false;
    shot.what = monitor == Program ? Shot::What::Sequence : monitor == Source ? Shot::What::Media : Shot::What::Angles;
    shot.project = m_project;
    shot.id = view.id;
    shot.width = view.width;
    shot.height = view.height;
    shot.seconds = seconds;
    shot.exact = exact;
    shot.playing = !exact;
    shot.proxies = m_proxies;
    shot.backwards = !exact && m_speed < 0;
    if (monitor == Program) {
        const flux::vision::Sequence *sequence = m_project.sequence(view.id);
        if (!sequence)
            return false;
        shot.frame = sequence->rate.framesFloor(seconds + 1e-6);
    }
    return true;
}

void Player::drawTo(Monitor monitor, const Shot &shot)
{
    int slot = -1;
    ComPtr<ID3D12Resource> texture;
    for (int waited = 0; slot < 0; ++waited) {
        {
            std::lock_guard lock(m_mutex);
            if (m_quit)
                return;
            Ring &ring = m_rings[monitor];
            if (ring.width != shot.width || ring.height != shot.height) {
                /* The interface keeps its own hold of the old ones. */
                ring.width = shot.width;
                ring.height = shot.height;
                ring.latest = -1;
                ++ring.generation;
                ring.held.fill(false);
                for (int i = 0; i < kSlots; ++i) {
                    D3D12_HEAP_PROPERTIES heap{};
                    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
                    D3D12_RESOURCE_DESC desc{};
                    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
                    desc.Width = UINT64(shot.width);
                    desc.Height = UINT(shot.height);
                    desc.DepthOrArraySize = desc.MipLevels = 1;
                    desc.Format = kSdrFormat;
                    desc.SampleDesc.Count = 1;
                    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                    ring.textures[std::size_t(i)].Reset();
                    if (FAILED(m_context->device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                                           nullptr, IID_PPV_ARGS(&ring.textures[std::size_t(i)]))))
                        return;
                }
            }
            const std::uint64_t done = m_readFence->GetCompletedValue();
            for (int i = 0; i < kSlots && slot < 0; ++i)
                if (i != ring.latest && !ring.held[std::size_t(i)] && ring.read[std::size_t(i)] <= done)
                    slot = i;
            if (slot < 0 && waited > 200)
                slot = (ring.latest + 1) % kSlots;
            if (slot >= 0)
                texture = ring.textures[std::size_t(slot)];
        }
        if (slot < 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::function<void(QImage)> look;
    if (monitor == Program) {
        std::lock_guard lock(m_mutex);
        if (m_look && (shot.exact || now_seconds() - m_lastLook > 0.08)) {
            look = m_look;
            m_lastLook = now_seconds();
        }
    }
    Renderer::Readback readback;
    const std::uint64_t fence = m_renderer->draw(shot, {texture.Get(), look ? &readback : nullptr});
    if (look) {
        QImage image(shot.width, shot.height, QImage::Format_RGBX8888);
        if (m_renderer->collect(readback, image.bits(), std::size_t(image.bytesPerLine()), false))
            look(std::move(image));
    }
    {
        std::lock_guard lock(m_mutex);
        Ring &ring = m_rings[monitor];
        ring.latest = slot;
        ring.fence = fence;
        if (monitor == Program)
            m_problems = m_renderer->problems();
    }
    ++m_drawn;
    emit shown(monitor);
}

void Player::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Vision pictures");
    qint64 last = -1;
    bool rested = true;
    std::unique_lock lock(m_mutex);
    while (!m_quit) {
        if (m_playing) {
            rested = false;
            const Monitor monitor = m_playingMonitor;
            const double at = positionLocked();
            const bool over = !m_loop && ((m_speed > 0 && at >= m_end - 1e-6) || (m_speed < 0 && at <= m_begin + 1e-6));
            if (over) {
                m_views[monitor].seconds = m_speed > 0 ? m_end : m_begin;
                m_views[monitor].dirty = true;
                m_playing = false;
                last = -1;
                lock.unlock();
                emit ended();
                lock.lock();
                continue;
            }
            const flux::vision::Sequence *sequence = m_project.sequence(m_views[Program].id);
            const MediaItem *media = m_project.item(m_views[Source].id);
            const double fps = monitor == Program ? (sequence ? sequence->rate.fps() : 25)
                                                  : (media && media->fps > 0 ? media->fps : 25);
            const qint64 frame = qint64(std::floor(at * fps + 1e-6));
            if (frame == last) {
                const double left = ((m_speed > 0 ? frame + 1 : frame) - at * fps) / fps / std::max(0.05, std::abs(m_speed));
                m_wake.wait_for(lock, std::chrono::microseconds(qint64(std::clamp(std::abs(left), 0.0005, 0.02) * 1e6)));
                continue;
            }
            if (last >= 0 && std::abs(m_speed) <= 1 && std::abs(frame - last) > 1)
                m_dropped += int(std::min<qint64>(std::abs(frame - last) - 1, 1000));
            last = frame;
            Shot shot, grid;
            const bool draw = shotOf(monitor, at, false, shot);
            const bool cameras = monitor == Program && m_views[Cameras].on &&
                                 shotOf(Cameras, m_camerasFollow ? (at - m_camerasOffset) * m_camerasRate : 0, false, grid);
            lock.unlock();
            const double begun = now_seconds();
            if (draw) {
                drawTo(monitor, shot);
                m_renderer->prepareAhead(shot);
            }
            if (cameras)
                drawTo(Cameras, grid);
            const double took = (now_seconds() - begun) * 1000;
            m_drawTime = m_drawTime > 0 ? m_drawTime * 0.9 + took * 0.1 : took;
            lock.lock();
            continue;
        }
        last = -1;
        int dirty = -1;
        for (int i = 0; i < MonitorCount && dirty < 0; ++i)
            if (m_views[std::size_t(i)].dirty)
                dirty = i;
        if (dirty >= 0) {
            rested = false;
            View &view = m_views[std::size_t(dirty)];
            view.dirty = false;
            Shot shot;
            if (shotOf(Monitor(dirty), view.seconds, true, shot)) {
                lock.unlock();
                m_busy = true;
                drawTo(Monitor(dirty), shot);
                m_busy = false;
                lock.lock();
            } else {
                lock.unlock();
                emit shown(dirty);
                lock.lock();
            }
            continue;
        }
        const double idle = now_seconds() - m_lastSeek;
        if (!m_jobs.empty() && idle > 0.25) {
            Job job = std::move(m_jobs.front());
            m_jobs.pop_front();
            rested = false;
            lock.unlock();
            job.done(m_renderer->image(job.shot));
            lock.lock();
            continue;
        }
        if (m_jobs.empty() && !rested) {
            /* Nothing for a moment: what is not needed any more goes. */
            if (m_wake.wait_for(lock, std::chrono::milliseconds(800)) == std::cv_status::timeout) {
                rested = true;
                lock.unlock();
                m_renderer->rest();
                lock.lock();
            }
        } else if (m_jobs.empty())
            m_wake.wait(lock);
        else
            m_wake.wait_for(lock, std::chrono::milliseconds(60));
    }
}

} // namespace flux::vision
