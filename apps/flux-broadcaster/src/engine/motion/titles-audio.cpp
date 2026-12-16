#include "titles-audio.h"

#include "title-audio-ring.h"
#include "../media/media-clock.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

namespace flux::broadcaster::engine {

namespace {

/* One title's samples on the media clock. */
class TitleBuffer final : public media::AudioInput {
public:
    void add(const float *samples, std::uint32_t frames, double time) { push(samples, frames, time); }
    std::string status() const override { return {}; }
};

double media_seconds_from_ns(std::int64_t ns)
{
    const long double ticks = static_cast<long double>(ns) * static_cast<long double>(media::qpc_frequency()) / 1e9L;
    return media::seconds_from_qpc(static_cast<std::int64_t>(ticks));
}

} // namespace

struct TitlesAudioInput::Ring {
    std::string key;
    HANDLE mapping = nullptr;
    TitleAudioRing *view = nullptr;
    std::uint64_t nextChunk = 0;
    std::shared_ptr<std::atomic<bool>> onProgram = std::make_shared<std::atomic<bool>>(false);
    TitleBuffer buffer;
    std::uint64_t lost = 0;

    ~Ring()
    {
        if (view)
            UnmapViewOfFile(view);
        if (mapping)
            CloseHandle(mapping);
    }

    /* Reader thread: the chunks written since the last call. */
    void drain(std::vector<float> &scratch)
    {
        const std::uint64_t count = view->chunkCount.load(std::memory_order_acquire);
        if (count - nextChunk > kTitleAudioChunks) {
            lost += count - nextChunk - kTitleAudioChunks;
            nextChunk = count - kTitleAudioChunks;
        }
        for (; nextChunk < count; ++nextChunk) {
            const TitleAudioChunk chunk = view->chunks[nextChunk % kTitleAudioChunks];
            if (chunk.frames == 0 || chunk.frames > kTitleAudioCapacity / 2)
                continue;
            scratch.resize(std::size_t(chunk.frames) * kTitleAudioChannels);
            for (std::uint32_t i = 0; i < chunk.frames; ++i) {
                const std::size_t at = std::size_t((chunk.firstFrame + i) % kTitleAudioCapacity) * 2;
                scratch[std::size_t(i) * 2] = view->samples[at];
                scratch[std::size_t(i) * 2 + 1] = view->samples[at + 1];
            }
            /* Overwritten while copied: the writer is a ring ahead. */
            const std::uint64_t latest = view->chunkCount.load(std::memory_order_acquire);
            if (latest - nextChunk > kTitleAudioChunks) {
                ++lost;
                continue;
            }
            const TitleAudioChunk newest = view->chunks[(latest - 1) % kTitleAudioChunks];
            if (newest.firstFrame + newest.frames - chunk.firstFrame > kTitleAudioCapacity) {
                ++lost;
                continue;
            }
            buffer.add(scratch.data(), chunk.frames, media_seconds_from_ns(chunk.timeNs));
        }
    }
};

std::shared_ptr<TitlesAudioInput> TitlesAudioInput::instance()
{
    static std::shared_ptr<TitlesAudioInput> input(new TitlesAudioInput());
    return input;
}

TitlesAudioInput::TitlesAudioInput()
{
    m_thread = std::thread([this] { run(); });
}

TitlesAudioInput::~TitlesAudioInput()
{
    m_stopping = true;
    if (m_thread.joinable())
        m_thread.join();
}

std::shared_ptr<std::atomic<bool>> TitlesAudioInput::add(const std::string &key, HANDLE mapping)
{
    auto ring = std::make_shared<Ring>();
    ring->key = key;
    ring->mapping = mapping;
    ring->view = static_cast<TitleAudioRing *>(
        MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(TitleAudioRing)));
    if (!ring->view || ring->view->magic != kTitleAudioMagic || ring->view->version != kTitleAudioVersion ||
        ring->view->rate != media::kAudioRate || ring->view->channels != media::kAudioChannels ||
        ring->view->capacity != kTitleAudioCapacity || ring->view->chunkCapacity != kTitleAudioChunks) {
        std::fprintf(stderr, "[motion] %s: title audio unavailable (no ring of version %u)\n", key.c_str(),
                     kTitleAudioVersion);
        return nullptr; /* the ring closes the mapping */
    }
    /* Only what is written from now on. */
    ring->nextChunk = ring->view->chunkCount.load(std::memory_order_acquire);
    std::lock_guard lock(m_mutex);
    m_rings[key] = ring;
    return ring->onProgram;
}

void TitlesAudioInput::remove(const std::string &key)
{
    std::shared_ptr<Ring> ring;
    {
        std::lock_guard lock(m_mutex);
        const auto found = m_rings.find(key);
        if (found == m_rings.end())
            return;
        ring = std::move(found->second);
        m_rings.erase(found);
    }
}

void TitlesAudioInput::run()
{
    SetThreadDescription(GetCurrentThread(), L"Flux Broadcaster title audio");
    std::vector<float> scratch;
    while (!m_stopping) {
        std::vector<std::shared_ptr<Ring>> rings;
        {
            std::lock_guard lock(m_mutex);
            for (const auto &[key, ring] : m_rings)
                rings.push_back(ring);
        }
        for (const auto &ring : rings)
            ring->drain(scratch);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void TitlesAudioInput::read(double start, std::uint32_t frames, float *out)
{
    std::fill(out, out + std::size_t(frames) * media::kAudioChannels, 0.0f);
    std::vector<std::shared_ptr<Ring>> rings;
    {
        std::lock_guard lock(m_mutex);
        for (const auto &[key, ring] : m_rings)
            rings.push_back(ring);
    }
    m_scratch.resize(std::size_t(frames) * media::kAudioChannels);
    for (const auto &ring : rings) {
        /* Every title's buffer is read, so one off the program does not
         * pile up; only those in the program are heard. */
        ring->buffer.read(start, frames, m_scratch.data());
        if (!ring->onProgram->load(std::memory_order_relaxed))
            continue;
        for (std::size_t i = 0; i < m_scratch.size(); ++i)
            out[i] += m_scratch[i];
    }
}

std::string TitlesAudioInput::status() const
{
    std::lock_guard lock(m_mutex);
    std::size_t live = 0;
    for (const auto &[key, ring] : m_rings)
        live += ring->onProgram->load() ? 1 : 0;
    if (m_rings.empty())
        return "No titles";
    return std::to_string(live) + " of " + std::to_string(m_rings.size()) + " title(s) in the program";
}

} // namespace flux::broadcaster::engine
