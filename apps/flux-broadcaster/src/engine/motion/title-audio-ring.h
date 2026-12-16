#pragma once

/* Audio of a Flux Motion title: the title server writes it into
 * shared memory that the broadcaster maps (the handle comes with "attached",
 * see Renderer/broadcaster-title-server.h in apps/flux-motion). The title
 * server declares the same layout in Renderer/broadcaster-title-audio.h:
 * change both together and bump kTitleAudioVersion.
 *
 * One writer (the title source's audio thread), one reader. The writer puts
 * interleaved stereo float samples at framesWritten % kTitleAudioCapacity,
 * then the chunk {first frame, time, frames} at chunkCount % kTitleAudioChunks,
 * then increments chunkCount (release). The reader takes the chunks it has
 * not seen; a chunk older than kTitleAudioChunks, or whose samples the writer
 * has overwritten since, is lost. Times are QPC nanoseconds of the first
 * sample (libobs' os_gettime_ns clock). */

#include <atomic>
#include <cstdint>

namespace flux::broadcaster::engine {

inline constexpr std::uint32_t kTitleAudioMagic = 0x414D5846; /* "FXMA" */
inline constexpr std::uint32_t kTitleAudioVersion = 1;
inline constexpr std::uint32_t kTitleAudioRate = 48000;
inline constexpr std::uint32_t kTitleAudioChannels = 2;
inline constexpr std::uint32_t kTitleAudioCapacity = 1u << 18; /* frames, 5.5 s */
inline constexpr std::uint32_t kTitleAudioChunks = 1024;

struct TitleAudioChunk {
    std::uint64_t firstFrame;
    std::int64_t timeNs;
    std::uint32_t frames;
    std::uint32_t reserved;
};

struct TitleAudioRing {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t rate;
    std::uint32_t channels;
    std::uint32_t capacity;
    std::uint32_t chunkCapacity;
    std::uint64_t reserved;
    alignas(64) std::atomic<std::uint64_t> chunkCount;
    alignas(64) TitleAudioChunk chunks[kTitleAudioChunks];
    alignas(64) float samples[std::size_t(kTitleAudioCapacity) * kTitleAudioChannels];
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(sizeof(TitleAudioChunk) == 24);

} // namespace flux::broadcaster::engine
