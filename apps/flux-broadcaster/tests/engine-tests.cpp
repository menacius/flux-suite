/* Tests of the engine parts that need no GPU or devices: audio filters,
 * the WebSocket API's framing, and the like. Each test returns an error
 * message, empty when it passed. */

#include "engine/engine.h"
#include "engine/late-frame-log.h"
#include "engine/media/asio-input.h"
#include "engine/media/audio-filters.h"
#include "engine/media/audio-mixer.h"
#include "engine/media/connection-quality.h"
#include "engine/media/encoding-profiles.h"
#include "engine/media/media-clock.h"
#include "engine/media/muxer.h"
#include "engine/media/video-encoder.h"
#include "engine/luma-wipes.h"
#include "engine/scene.h"
#include "engine/transition-table.h"
#include "engine/projector-timers.h"
#include "engine/teleprompter.h"
#include "engine/d3d12/d3d12-context.h"
#include "engine/sources/camera-source.h"
#include "engine/sources/frame-cadence.h"
#include "engine/sources/frame-health.h"
#include "engine/sources/image-source.h"
#include "engine/sources/media-source.h"
#include "engine/sources/subtitle-overlay.h"
#include "engine/plugins/plugin-manager.h"
#include "flux-render/camera-motion.h"

#include <windows.h>
#include <filesystem>
#include <fstream>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <cstdio>
#include <functional>
#include <random>
#include <thread>
#include <cstdlib>
#include <string>
#include <vector>

using namespace flux::broadcaster;

namespace {

double rms(const std::vector<float> &samples, std::size_t from)
{
    double sum = 0;
    for (std::size_t i = from; i < samples.size(); ++i)
        sum += double(samples[i]) * samples[i];
    return std::sqrt(sum / double(std::max<std::size_t>(1, samples.size() - from)));
}

std::vector<float> run_filter(const std::string &kind, std::map<std::string, double> values, std::vector<float> in)
{
    media::AudioFilterChain chain({media::AudioFilterSpec{kind, kind, true, std::move(values)}});
    for (std::size_t at = 0; at < in.size(); at += media::kAudioBlock * media::kAudioChannels)
        chain.process(in.data() + at,
                      std::uint32_t(std::min<std::size_t>(media::kAudioBlock * media::kAudioChannels, in.size() - at) /
                                    media::kAudioChannels));
    return in;
}

std::string noise_suppression_reduces_noise()
{
    std::mt19937 random(7);
    std::normal_distribution<float> noise(0.0f, 0.05f);
    std::vector<float> in(std::size_t(media::kAudioRate) * 3 * media::kAudioChannels);
    for (float &s : in)
        s = noise(random);
    /* After a second of learning the noise (-26 dBFS white noise), Speex
     * takes it 10 dB down; RNNoise, trained on speech and real noise, less
     * on synthetic white noise: 3 dB. */
    std::string error;
    for (const auto &[kind, most] : {std::pair{"noise_suppress", 0.708}, std::pair{"noise_suppress_speex", 0.316}}) {
        const auto out = run_filter(kind, {}, in);
        const double before = rms(in, in.size() / 3), after = rms(out, out.size() / 3);
        std::printf("  %s: %.1f dB\n", kind, 20 * std::log10(after / before));
        if (!(after < before * most))
            error += std::string(kind) + " too little; ";
    }
    return error;
}

std::string noise_suppression_delay_is_10ms()
{
    /* An impulse comes out 480 samples later (RNNoise at mix 0: the dry path). */
    std::vector<float> in(std::size_t(media::kAudioBlock) * 4 * media::kAudioChannels, 0.0f);
    in[100 * media::kAudioChannels] = 1.0f;
    const auto out = run_filter("noise_suppress", {{"mix", 0.0}}, in);
    const std::size_t at = (100 + 480) * media::kAudioChannels;
    if (std::abs(out[at] - 1.0f) > 1e-5f)
        return "impulse at " + std::to_string(at) + " is " + std::to_string(out[at]);
    return {};
}

/* FLUX_TEST_MEDIA names a video file (H.264 or HEVC, 8-bit BT.709): it
 * decodes on the GPU and queues pictures, which stay on the GPU when the
 * source has the engine's device. Skipped without it. */
std::string media_source_decodes_on_gpu()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    {
        engine::MediaSource source(settings);
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        const std::string status = source.status();
        std::printf("  status: %s, %zu queued\n", status.c_str(), source.queued());
        if (status.find("(GPU)") == std::string::npos)
            return "not decoded on the GPU: " + status;
        if (source.queued() == 0)
            return "no pictures queued";
        if (source.queuedOnGpu() != 0)
            return "pictures on the GPU without the engine's device";
    }
    engine::D3D12Context context;
    engine::MediaSource source(settings, &context);
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    std::printf("  with the engine's device: %zu queued, %zu on the GPU\n", source.queued(), source.queuedOnGpu());
    if (source.queued() == 0)
        return "no pictures queued with the engine's device";
    if (source.queuedOnGpu() != source.queued())
        return "pictures read back with the engine's device";
    return {};
}

/* Sound that is cut while it plays fades out over a moment instead of
 * stopping on a sample. */
std::string audio_cut_does_not_thump()
{
    struct Input final : media::AudioInput {
        std::string status() const override { return {}; }
        using media::AudioInput::push;
        using media::AudioInput::reset;
    } input;
    constexpr std::uint32_t kBlock = 480;
    const std::vector<float> level(std::size_t(kBlock) * 4 * media::kAudioChannels, 0.5f);
    std::vector<float> out(std::size_t(kBlock) * media::kAudioChannels);
    const double step = double(kBlock) / media::kAudioRate;
    input.push(level.data(), kBlock * 4, 1.0);
    input.read(1.0, kBlock, out.data());
    input.reset();
    float last = 0.5f;
    for (int block = 1; block <= 3; ++block) {
        input.read(1.0 + block * step, kBlock, out.data());
        for (std::size_t i = 0; i < out.size(); i += media::kAudioChannels) {
            if (std::abs(out[i] - last) > 0.002f)
                return "a step of " + std::to_string(out[i] - last);
            last = out[i];
        }
    }
    return last == 0.0f ? std::string() : "did not fall silent";
}

/* A file that starts after the transition: ready on its first picture and
 * silent until then, and started by the end of the transition; back to the
 * start when it leaves the program. FLUX_TEST_MEDIA, with sound. */
std::string media_source_waits_for_the_transition()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.start = engine::MediaStart::AfterTransition;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    pause(1200);
    auto state = source.state();
    std::printf("  waiting: %s, position %.3f, %zu queued, %.0f%% in memory\n", source.status().c_str(), state.position,
                source.queued(), state.preloaded * 100);
    if (!state.waiting || state.position > 0.001)
        return "does not wait at the start";
    if (state.preloaded < 1.0)
        return "not in memory";
    if (source.queued() < 2)
        return "the first pictures are not ready";
    source.setOnAir(engine::OnAir::Entering, media::now_seconds());
    pause(300);
    if (!source.state().waiting)
        return "started with the transition, not after it";
    const double start = media::now_seconds();
    source.setOnAir(engine::OnAir::On, start);
    pause(700);
    state = source.state();
    const double expected = media::now_seconds() - start;
    std::printf("  started: position %.3f after %.3f s\n", state.position, expected);
    if (state.waiting || std::abs(state.position - expected) > 0.02)
        return "did not start when the transition ended";
    source.setOnAir(engine::OnAir::Off, media::now_seconds());
    pause(700);
    state = source.state();
    if (!state.waiting || state.position > 0.001)
        return "did not go back to the start when it left the program";
    return {};
}

/* While the program's window is not open yet a file that always plays stands
 * ready at its start; then it plays, in the program or not. FLUX_TEST_MEDIA. */
std::string media_source_waits_for_the_window()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    for (const engine::OnAir place : {engine::OnAir::Off, engine::OnAir::On}) {
        engine::g_sourcesHeld = true;
        engine::MediaSettings settings;
        settings.path = path;
        engine::MediaSource source(settings);
        for (int i = 0; i < 12; ++i) {
            source.setOnAir(engine::OnAir::Off, media::now_seconds());
            pause(100);
        }
        const auto before = source.state();
        engine::g_sourcesHeld = false;
        if (!before.waiting || before.position > 0.001 || source.queued() < 2)
            return "played before the window opened, or was not ready";
        if (source.starting())
            return "still counts as loading while it waits";
        const double start = media::now_seconds();
        source.setOnAir(place, start);
        pause(700);
        const auto state = source.state();
        const double expected = media::now_seconds() - start;
        std::printf("  %s: position %.3f after %.3f s\n", place == engine::OnAir::On ? "on air" : "off air",
                    state.position, expected);
        if (state.waiting || std::abs(state.position - expected) > 0.02)
            return "did not start with the window";
    }
    return {};
}

/* A file that starts at the transition point: waits before it, plays from
 * it, and goes on if the T-bar is taken back. FLUX_TEST_MEDIA. */
std::string media_source_starts_at_the_transition_point()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.start = engine::MediaStart::AtTransitionPoint;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    pause(1200);
    source.setOnAir(engine::OnAir::Entering, media::now_seconds());
    pause(300);
    if (!source.state().waiting)
        return "started before the transition point";
    source.setOnAir(engine::OnAir::PastPoint, media::now_seconds());
    pause(500);
    if (source.state().waiting || source.state().position < 0.2)
        return "did not start at the transition point";
    source.setOnAir(engine::OnAir::Entering, media::now_seconds());
    pause(300);
    if (source.state().waiting || source.state().position < 0.5)
        return "stopped when the transition was taken back";
    source.setOnAir(engine::OnAir::Off, media::now_seconds());
    pause(700);
    if (!source.state().waiting)
        return "did not go back to the start when it left the program";
    return {};
}

/* A file that leaves the program plays until the transition is over, by
 * whichever rule it starts, for the transition to fade its sound; then it
 * goes back to the start. FLUX_TEST_MEDIA. */
std::string media_source_plays_until_it_is_gone()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    for (const auto start : {engine::MediaStart::WithProgram, engine::MediaStart::AtTransitionPoint,
                             engine::MediaStart::AfterTransition}) {
        engine::MediaSettings settings;
        settings.path = path;
        settings.start = start;
        engine::MediaSource source(settings);
        const std::string rule = "start " + std::to_string(int(start)) + ": ";
        pause(1200);
        source.setOnAir(engine::OnAir::On, media::now_seconds());
        pause(400);
        const double was = source.state().position;
        source.setOnAir(engine::OnAir::On, media::now_seconds()); /* leaving */
        pause(300);
        if (const auto state = source.state(); state.paused || state.position < was + 0.1)
            return rule + "stopped while leaving";
        source.setOnAir(engine::OnAir::Off, media::now_seconds());
        pause(700);
        if (const auto state = source.state(); !state.waiting || state.position > 0.001)
            return rule + "did not go back to the start once gone";
    }
    return {};
}

/* A stinger's editor holds the waiting video on a picture: that place, not
 * moving; and it still starts from the beginning on air. FLUX_TEST_MEDIA. */
std::string media_source_is_held_for_an_editor()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.start = engine::MediaStart::WithProgram;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    pause(1200);
    for (const double at : {2.0, 1.0, 3.0}) {
        source.hold(at);
        pause(500);
        if (!source.state().waiting || source.queued() == 0)
            return "no picture held at " + std::to_string(at);
    }
    source.setOnAir(engine::OnAir::On, media::now_seconds());
    pause(700);
    const auto state = source.state();
    if (state.waiting || state.position < 0.3 || state.position > 1.0)
        return "did not start from the beginning: " + std::to_string(state.position);
    source.hold(2.0);
    pause(300);
    if (source.state().waiting)
        return "held while on air";
    return {};
}

/* A paused file sought and played straight after plays from the new place,
 * however soon the play comes; only sought, it stays paused there, also when
 * sought again at once (a slider dragged). FLUX_TEST_MEDIA. */
std::string media_source_plays_after_a_paused_seek()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    pause(1200);
    /* At once, while the new place's picture is awaited, and once paused there. */
    for (const int after : {0, 20, 150, 300, 600}) {
        const std::string when = "play " + std::to_string(after) + " ms after the seek: ";
        source.pause();
        pause(300);
        if (!source.state().paused)
            return when + "not paused before it";
        source.seek(2.0, true);
        pause(after);
        if (after >= 20 && (!source.state().paused || std::abs(source.state().position - 2.0) > 0.001))
            return when + "not shown as paused at the new place";
        source.play();
        pause(700);
        auto state = source.state();
        std::printf("  %s%s, position %.3f\n", when.c_str(), state.paused ? "paused" : "playing", state.position);
        if (state.paused)
            return when + "stayed paused";
        if (state.position < 2.3 || state.position > 3.0)
            return when + "plays from the wrong place, " + std::to_string(state.position);
        /* The place sought is forgotten: a pause now is where it plays. */
        source.pause();
        pause(200);
        state = source.state();
        if (!state.paused || state.position < 2.3)
            return when + "a later pause went back, " + std::to_string(state.position);
        source.play();
        pause(200);
    }
    source.pause();
    pause(300);
    source.seek(1.0, true);
    pause(800);
    if (!source.state().paused || std::abs(source.state().position - 1.0) > 0.001)
        return "only sought, it did not stay paused at the new place";
    for (const double at : {1.5, 2.0, 2.5, 3.0}) {
        source.seek(at, true);
        pause(100);
    }
    pause(700);
    const auto state = source.state();
    if (!state.paused || std::abs(state.position - 3.0) > 0.001)
        return "sought again and again, it did not stay paused at the last place, " + std::to_string(state.position);
    return {};
}

/* The sound of a source as the mixer reads it, from now on. The test files'
 * sound says where in the file it is: a sample at t seconds is t / 40. */
struct PlacesHeard {
    explicit PlacesHeard(engine::Source &source) : input(source.audio()) {}
    std::shared_ptr<media::AudioInput> input;
    double at = media::now_seconds() - 0.06;
    std::vector<double> places; /* seconds in the file, 48 a millisecond; -1: silence */

    void listen(double seconds)
    {
        std::vector<float> block(std::size_t(media::kAudioBlock) * media::kAudioChannels);
        for (const double end = media::now_seconds() + seconds; media::now_seconds() < end;) {
            while (media::now_seconds() - 0.06 < at + double(media::kAudioBlock) / media::kAudioRate)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            input->read(at, media::kAudioBlock, block.data());
            at += double(media::kAudioBlock) / media::kAudioRate;
            for (std::size_t i = 0; i < block.size(); i += media::kAudioChannels)
                places.push_back(block[i] == 0.0f ? -1.0 : double(block[i]) * 40.0);
        }
    }
    /* The stretches played without a break: {from, to}; and the longest
     * silence after the first sound, seconds. */
    std::vector<std::pair<double, double>> stretches(double &silence) const
    {
        std::vector<std::pair<double, double>> list;
        std::size_t quiet = 0, longest = 0;
        double last = -10;
        for (const double place : places) {
            if (place < 0) {
                longest = list.empty() ? 0 : std::max(longest, ++quiet);
                continue;
            }
            quiet = 0;
            if (std::abs(place - last) > 0.003)
                list.push_back({place, place});
            list.back().second = last = place;
        }
        silence = double(longest) / media::kAudioRate;
        /* The fade of a sound cut off is no stretch. */
        std::erase_if(list, [](const auto &stretch) { return stretch.second - stretch.first < 0.01; });
        return list;
    }
};

std::string stretches_text(const std::vector<std::pair<double, double>> &list)
{
    std::string text;
    for (const auto &[from, to] : list) {
        char part[48];
        std::snprintf(part, sizeof part, " %.3f-%.3f", from, to);
        text += part;
    }
    return text;
}

/* A section of a file plays from its In to its Out, again and again without a
 * hole; its times are the section's. FLUX_TEST_RAMP: a file whose sound is
 * t / 40 (30 s, key frames far apart); FLUX_TEST_COVER: a sound file like it
 * with a cover. */
std::string media_section_plays_from_in_to_out()
{
    for (const char *name : {"FLUX_TEST_RAMP", "FLUX_TEST_COVER"}) {
        char path[1024] = {};
        std::size_t length = 0;
        if (getenv_s(&length, path, sizeof path, name) != 0 || length == 0)
            continue;
        const std::string what = std::string(name) + ": ";
        engine::MediaSettings settings;
        settings.path = path;
        settings.in = 5.3;
        settings.out = 6.1;
        {
            engine::MediaSource source(settings);
            PlacesHeard heard(source);
            heard.listen(4.0);
            const auto state = source.state();
            double silence = 0;
            const auto list = heard.stretches(silence);
            std::printf("  %splays%s; silence %.3f s; %.3f of %.3f s, in %.1f of %.1f\n", what.c_str(),
                        stretches_text(list).c_str(), silence, state.position, state.duration, state.in, state.fileDuration);
            if (std::abs(state.duration - 0.8) > 0.001 || state.position > 0.8 || std::abs(state.fileDuration - 30) > 0.1)
                return what + "the times are not the section's";
            if (list.size() < 4)
                return what + "it does not play again and again";
            for (std::size_t i = 0; i < list.size(); ++i)
                if (std::abs(list[i].first - 5.3) > 0.03 || (i + 1 < list.size() && std::abs(list[i].second - 6.1) > 0.002))
                    return what + "it does not play from In to Out";
            if (silence > 0.03)
                return what + "a hole between two passes";
        }
        /* Not again: it stands at its end, and plays again from its start. */
        settings.loop = false;
        engine::MediaSource source(settings);
        PlacesHeard heard(source);
        heard.listen(1.6);
        auto state = source.state();
        if (!state.ended || std::abs(state.position - 0.8) > 0.001)
            return what + "it does not end at Out";
        source.play();
        heard.listen(0.5);
        source.seek(0.4);
        heard.listen(0.2);
        state = source.state();
        double silence = 0;
        const auto list = heard.stretches(silence);
        std::printf("  %sonce%s, then at %.3f\n", what.c_str(), stretches_text(list).c_str(), state.position);
        if (list.size() < 3 || std::abs(list[0].second - 6.1) > 0.002 || std::abs(list[1].first - 5.3) > 0.03 ||
            std::abs(list[2].first - 5.7) > 0.03)
            return what + "it does not play once, again, and from the place sought";
    }
    return {};
}

/* A playlist of sections, changed while it is on air: what plays goes on
 * through every change. FLUX_TEST_RAMP, FLUX_TEST_COVER as another file. */
std::string media_playlist_changes_on_air()
{
    char path[1024] = {}, other[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_RAMP") != 0 || length == 0 ||
        getenv_s(&length, other, sizeof other, "FLUX_TEST_COVER") != 0 || length == 0)
        return {};
    using Item = engine::MediaItem;
    const Item a{path, 3.0, 3.6}, b{path, 10.0, 10.6}, c{other, 20.0, 20.6};
    engine::MediaSettings settings;
    settings.playlist = {a, b};
    double silence = 0;
    {
        engine::MediaSource source(settings);
        PlacesHeard heard(source);
        heard.listen(3.2);
        const auto list = heard.stretches(silence);
        std::printf("  two sections of a file:%s; silence %.3f s\n", stretches_text(list).c_str(), silence);
        if (list.size() < 4 || std::abs(list[0].second - 3.6) > 0.002 || std::abs(list[1].first - 10.0) > 0.03 ||
            std::abs(list[2].first - 3.0) > 0.03 || silence > 0.03)
            return "sections of one file do not follow each other without a hole";
    }
    {
        settings.playlist = {a, c};
        engine::MediaSource source(settings);
        PlacesHeard heard(source);
        heard.listen(2.4);
        const auto list = heard.stretches(silence);
        std::printf("  sections of two files:%s; silence %.3f s\n", stretches_text(list).c_str(), silence);
        if (list.size() < 3 || std::abs(list[1].first - 20.0) > 0.03 || std::abs(list[1].second - 20.6) > 0.002 ||
            std::abs(list[2].first - 3.0) > 0.03)
            return "sections of two files do not follow each other";
    }
    /* On air: another item in front, a section changed, the item taken off. */
    const Item first{path, 2.0, 6.0};
    settings.playlist = {first, b};
    engine::MediaSource source(settings);
    source.setOnAir(engine::OnAir::On, media::now_seconds());
    PlacesHeard heard(source);
    heard.listen(1.0);
    settings.playlist = {c, b, first};
    source.apply(settings);
    if (source.state().index != 2 || source.state().count != 3)
        return "the item playing was lost when the list changed";
    heard.listen(0.4);
    const Item longer{path, 2.5, 5.0};
    settings.playlist = {c, b, longer};
    source.apply(settings);
    heard.listen(0.2);
    if (std::abs(source.state().duration - 2.5) > 0.001 || source.state().index != 2)
        return "a new section around the place playing did not apply";
    settings.playlist = {c, b};
    source.apply(settings);
    if (source.state().index != -1)
        return "the item taken off still counts as in the list";
    heard.listen(3.0);
    auto list = heard.stretches(silence);
    std::printf("  changed on air:%s; now item %d\n", stretches_text(list).c_str(), source.state().index);
    if (list.empty() || std::abs(list[0].first - 2.0) > 0.03 || std::abs(list[0].second - 5.0) > 0.002)
        return "a change broke what plays on air";
    if (list.size() < 2 || std::abs(list[1].first - 20.0) > 0.03)
        return "after the item taken off, the list does not go on";

    /* A section elsewhere: on air from the next pass, off air at once. */
    engine::MediaSettings one;
    one.path = path;
    one.in = 2.0;
    one.out = 4.0;
    engine::MediaSource single(one);
    single.setOnAir(engine::OnAir::On, media::now_seconds());
    PlacesHeard sound(single);
    sound.listen(0.6);
    one.in = 12.0;
    one.out = 16.0;
    single.apply(one);
    sound.listen(2.2);
    list = sound.stretches(silence);
    std::printf("  another section on air:%s\n", stretches_text(list).c_str());
    if (list.size() != 2 || std::abs(list[0].second - 4.0) > 0.002 || std::abs(list[1].first - 12.0) > 0.03)
        return "another section on air did not wait for this pass to end";
    single.setOnAir(engine::OnAir::Off, media::now_seconds());
    one.in = 22.0;
    one.out = 24.0;
    single.apply(one);
    sound.listen(0.6);
    list = sound.stretches(silence);
    std::printf("  and off air:%s\n", stretches_text(list).c_str());
    return list.size() >= 3 && std::abs(list[2].first - 22.0) < 0.03 ? "" : "another section off air did not play at once";
}

/* A section that waits for the program stands on its In, takes a new one
 * while it waits, and starts there. FLUX_TEST_RAMP. */
std::string media_section_waits_for_the_program()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_RAMP") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.in = 9.9;
    settings.start = engine::MediaStart::WithProgram;
    engine::MediaSource source(settings);
    PlacesHeard heard(source);
    heard.listen(1.0);
    if (!source.state().waiting || source.state().position != 0)
        return "it does not wait at its In";
    settings.in = 18.0;
    settings.out = 18.5;
    settings.loop = false;
    source.apply(settings);
    heard.listen(1.0);
    source.setOnAir(engine::OnAir::On, media::now_seconds());
    heard.listen(1.0);
    double silence = 0;
    const auto list = heard.stretches(silence);
    std::printf("  heard%s\n", stretches_text(list).c_str());
    if (list.size() != 1 || std::abs(list[0].first - 18.0) > 0.03 || std::abs(list[0].second - 18.5) > 0.002)
        return "it does not start at the In it was given while waiting";
    return source.state().ended ? "" : "it does not end at Out";
}

/* The mode a camera opens in: chosen, or as the user set it. */
std::string camera_mode_rules()
{
    const std::vector<engine::CameraMode> modes{{1280, 720, 60, "MJPEG"}, {3840, 2160, 15, "MJPEG"},
                                                {1920, 1080, 25, "YUY2"}, {1920, 1080, 30, "NV12"},
                                                {1920, 1080, 60, "MJPEG"}, {1920, 1080, 29.97, "MJPEG"},
                                                {7680, 4320, 30, "MJPEG"}};
    bool found = false;
    engine::CameraSettings settings;
    if (engine::choose_camera_mode(modes, settings, found) != 4 || !found)
        return "automatic is not the largest smooth mode";
    if (engine::choose_camera_mode({}, settings, found) != -1)
        return "no modes should give none";
    const auto choose = [&](double fps, const char *format, std::uint32_t width = 1920, std::uint32_t height = 1080) {
        settings.custom = true;
        settings.width = width;
        settings.height = height;
        settings.fps = fps;
        settings.format = format;
        return engine::choose_camera_mode(modes, settings, found);
    };
    if (choose(0, "") != 4 || !found)
        return "the highest rate of a size";
    if (choose(25, "") != 2 || !found)
        return "a rate of a size";
    if (choose(30, "NV12") != 3 || choose(30, "MJPEG") != 5 || !found)
        return "a rate in a format";
    if (choose(50, "YUY2") != 2 || found)
        return "the nearest rate, told as another";
    if (choose(0, "H.264") != 4 || found)
        return "a format the size lacks, told as another";
    if (choose(0, "", 7680, 4320) != 6 || !found)
        return "a size over the automatic limit";
    return choose(0, "", 640, 480) == 4 && !found ? "" : "a size that is gone: automatic";
}

/* Preload Video to RAM (decodeToMemory): the whole file is decoded on
 * opening, then plays from memory at its pace, and plays again from the
 * start. FLUX_TEST_MEDIA. */
std::string media_source_plays_decoded_from_memory()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.loop = false;
    settings.decodeToMemory = true;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    const double opened = media::now_seconds();
    while (source.state().decoded < 1.0 && media::now_seconds() - opened < 20.0)
        pause(20);
    auto state = source.state();
    std::printf("  decoded in %.2f s: %s, %.0f%%\n", media::now_seconds() - opened, source.status().c_str(),
                state.decoded * 100);
    if (state.decoded < 1.0)
        return "not decoded into memory";
    pause(200);
    const double start = source.state().position;
    pause(500);
    state = source.state();
    std::printf("  playing: position %.3f to %.3f, %zu queued\n", start, state.position, source.queued());
    if (state.position - start < 0.4 || state.position - start > 0.6)
        return "does not play at its pace from memory";
    if (source.queued() == 0)
        return "no pictures queued from memory";
    source.restart();
    pause(300);
    state = source.state();
    if (state.position > 0.35 || source.state().decoded < 1.0)
        return "does not play again from the start, from memory";
    return {};
}

/* A file with picture and sound, one of them left out: no sound (not in the
 * mixer) or no picture, and the file still reports both. FLUX_TEST_MEDIA. */
std::string media_source_leaves_out_a_stream()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    for (const bool video : {true, false}) {
        engine::MediaSettings settings;
        settings.path = path;
        settings.skipAudio = video;
        settings.skipVideo = !video;
        engine::MediaSource source(settings);
        const double opened = media::now_seconds();
        while (!source.state().fileVideo && media::now_seconds() - opened < 5.0)
            pause(20);
        pause(500);
        const auto state = source.state();
        std::printf("  %s only: video %d audio %d sound %d queued %zu (file %d/%d)\n", video ? "video" : "audio",
                    state.hasVideo, state.hasAudio, source.audio()->hasSound(), source.queued(), state.fileVideo,
                    state.fileAudio);
        if (!state.fileVideo || !state.fileAudio)
            return {}; /* the clip lacks one of the two */
        if (video && (state.hasAudio || source.audio()->hasSound() || !state.hasVideo || source.queued() == 0))
            return "video only: the sound is still loaded";
        if (!video && (state.hasVideo || source.queued() != 0 || !source.audio()->hasSound()))
            return "audio only: the picture is still loaded";
    }
    return {};
}

/* Restart off: held while out of the program and resumed; close when
 * inactive: the file is let go and opened again. FLUX_TEST_MEDIA. */
std::string media_source_holds_and_closes()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    settings.start = engine::MediaStart::WithProgram;
    settings.restartOnActive = false;
    settings.closeWhenInactive = true;
    engine::MediaSource source(settings);
    const auto pause = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    pause(300);
    if (source.state().preloaded >= 0 || source.status().find("Closed") == std::string::npos)
        return "opened though nothing shows it: " + source.status();
    source.setInUse(true); /* in the preview */
    pause(1200);
    if (!source.state().waiting)
        return "does not wait in the preview";
    source.setOnAir(engine::OnAir::On, media::now_seconds());
    pause(900);
    source.setOnAir(engine::OnAir::Off, media::now_seconds());
    pause(500);
    const double held = source.state().position;
    pause(400);
    if (!source.state().paused || std::abs(source.state().position - held) > 0.001 || held < 0.5)
        return "not held where it was: " + std::to_string(held);
    source.setOnAir(engine::OnAir::On, media::now_seconds());
    pause(600);
    const double on = source.state().position;
    std::printf("  held at %.3f, %.3f after 0.6 s more\n", held, on);
    if (on < held + 0.3 || on > held + 0.8)
        return "did not go on from where it was";
    source.setInUse(false);
    pause(500);
    if (source.status().find("Closed") == std::string::npos || source.state().preloaded >= 0 || source.queued() != 0)
        return "not closed: " + source.status();
    source.setInUse(true);
    pause(1000);
    if (source.status().find("Closed") != std::string::npos || source.state().preloaded < 1.0)
        return "not opened again: " + source.status();
    return {};
}

/* Settings changed while a file plays: it goes on where it was, hardware
 * decoding and preload included, with no gap in its sound. */
std::string media_settings_change_in_place()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    engine::MediaSettings settings;
    settings.path = path;
    engine::MediaSource source(settings);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::vector<float> block(media::kAudioBlock * 2);
    double at = media::now_seconds() - 0.06;
    const double started = media::now_seconds();
    const double from = source.state().position;
    std::size_t holes = 0, run = 0;
    for (int i = 0; i < 190; ++i) { /* 4 s */
        if (i == 20)
            settings.loop = false;
        else if (i == 40)
            settings.hardware = false;
        else if (i == 90)
            settings.preload = false;
        else if (i == 140)
            settings.hardware = true;
        if (i == 20 || i == 40 || i == 90 || i == 140)
            source.apply(settings);
        while (media::now_seconds() - 0.06 < at + double(media::kAudioBlock) / media::kAudioRate)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        source.audio()->read(at, media::kAudioBlock, block.data());
        at += double(media::kAudioBlock) / media::kAudioRate;
        for (std::size_t f = 0; f < media::kAudioBlock; ++f) {
            if (block[f * 2] == 0.0f) {
                if (++run == 24)
                    ++holes;
            } else {
                run = 0;
            }
        }
    }
    const double moved = source.state().position - from, passed = media::now_seconds() - started;
    std::printf("  moved %.3f s in %.3f s, %zu holes\n", moved, passed, holes);
    if (std::abs(moved - passed) > 0.15)
        return "did not play on: " + std::to_string(moved) + " in " + std::to_string(passed) + " " + source.status();
    if (holes)
        return "holes in the sound";
    settings.hardware = false;
    source.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const double held = source.state().position;
    source.apply(settings);
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    if (!source.state().paused || std::abs(source.state().position - held) > 0.05)
        return "did not stay paused: " + std::to_string(source.state().position) + " from " + std::to_string(held);
    return {};
}

/* A file's sound, read as the mixer reads it, has no holes, with the
 * picture decoded on the GPU or not. FLUX_TEST_MEDIA: a file with a tone. */
std::string media_sound_is_continuous()
{
    char path[1024] = {};
    std::size_t length = 0;
    if (getenv_s(&length, path, sizeof path, "FLUX_TEST_MEDIA") != 0 || length == 0)
        return {};
    std::string failed;
    for (const bool hardware : {false, true}) {
        engine::MediaSettings settings;
        settings.path = path;
        settings.hardware = hardware;
        engine::MediaSource source(settings);
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        std::vector<float> block(media::kAudioBlock * 2);
        double at = media::now_seconds() - 0.06;
        std::size_t holes = 0, silent = 0, run = 0;
        double lead = 1e9;
        for (int i = 0; i < 280; ++i) { /* 6 s */
            while (media::now_seconds() - 0.06 < at + double(media::kAudioBlock) / media::kAudioRate)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            lead = std::min(lead, source.audio()->stats().lastTime - at);
            source.audio()->read(at, media::kAudioBlock, block.data());
            at += double(media::kAudioBlock) / media::kAudioRate;
            for (std::size_t f = 0; f < media::kAudioBlock; ++f) {
                if (block[f * 2] == 0.0f) {
                    ++silent;
                    if (++run == 24)
                        ++holes;
                } else {
                    run = 0;
                }
            }
        }
        const auto stats = source.audio()->stats();
        std::printf("  %s: %zu holes, %zu silent samples, %llu resyncs, lead %.0f ms\n", hardware ? "GPU" : "CPU", holes, silent,
                    static_cast<unsigned long long>(stats.resyncs), lead * 1000);
        if (holes > 0)
            failed += std::string(hardware ? " GPU" : " CPU") + " has holes;";
    }
    return failed;
}

/* ---- transitions and the mixer ---- */

std::string transition_sound_follows_the_picture()
{
    /* As OBS's transitions mix their sound: Fade and Luma Wipe evenly,
     * Swipe and Slide eased, Fade to Color out to its point and in after. */
    using engine::TransitionKind;
    for (const double at : {0.0, 0.25, 0.5, 0.75}) {
        const float t = float(at), eased = engine::cubic_ease_in_out(t);
        for (const TransitionKind kind : {TransitionKind::Fade, TransitionKind::LumaWipe}) {
            const auto l = engine::transition_levels({.kind = kind}, at);
            if (std::abs(l.out - (1.0f - t)) > 1e-4f || std::abs(l.in - t) > 1e-4f)
                return "a fade does not mix its sound evenly at " + std::to_string(at);
        }
        for (const TransitionKind kind : {TransitionKind::Slide, TransitionKind::Swipe}) {
            const auto l = engine::transition_levels({.kind = kind}, at);
            if (std::abs(l.out - (1.0f - eased)) > 1e-4f || std::abs(l.in - eased) > 1e-4f)
                return "a slide does not mix its sound as it moves at " + std::to_string(at);
        }
        const auto l = engine::transition_levels({.kind = TransitionKind::FadeColor}, at);
        if (l.out > 1e-4f && l.in > 1e-4f)
            return "through black, both scenes are heard at once";
    }
    if (std::abs(engine::cubic_ease_in_out(0.25f) - 0.0625f) > 1e-6f ||
        std::abs(engine::cubic_ease_in_out(0.75f) - 0.9375f) > 1e-6f)
        return "the easing of Swipe and Slide is not OBS's";
    const engine::ActiveTransition fade{.kind = TransitionKind::Fade};
    const auto start = engine::transition_levels(fade, 0), end = engine::transition_levels(fade, 1);
    if (start.out != 1.0f || start.in > 1e-4f || end.out > 1e-4f || std::abs(end.in - 1.0f) > 1e-4f)
        return "a crossfade does not go from one scene to the other";

    media::LevelEnvelope envelope;
    for (int i = 0; i <= 600; ++i) /* longer than it remembers */
        envelope.set(i / 60.0, i < 540 ? 0.0f : float(i - 540) / 60.0f);
    if (std::abs(envelope.at(9.508) - 0.508f) > 1e-3f || envelope.at(20.0) != 1.0f)
        return "the level between two pictures is " + std::to_string(envelope.at(9.508));
    return {};
}

/* A stinger's sound goes by its transition point; the T-bar holds a
 * transition where it is; fade to black takes its time; a hidden layer is
 * drawn until its hide transition is over. */
std::string transition_table_rules()
{
    engine::TransitionTable table;
    const auto runs = [&](engine::SceneId from, engine::SceneId to, std::set<engine::TransitionTable::Camera> leaving = {},
                          std::set<engine::TransitionTable::Camera> coming = {}) {
        const engine::TransitionRule *rule = table.resolve(from, to, leaving, coming);
        return rule ? rule->transition : 0;
    };
    table.rules = {{{0, "1", "2"}, {10}}, {{0, "1", ""}, {11}}, {{0, "", "3"}, {12}},
                   {{7, "wide", "close"}, {20}}, {{7, "wide", ""}, {21}}, {{7, "", "wide"}, {22}}};
    if (runs(1, 2) != 10 || runs(1, 3) != 11 || runs(2, 3) != 12 || runs(2, 1) != 0)
        return "scenes: the exact pair, then from it to any, then from any to it";
    if (runs(1, 1) != 0 || runs(3, 3) != 12)
        return "a scene that stays has a rule from it to any";
    if (runs(3, 3, {{7, "wide"}}, {{7, "close"}}) != 20 || runs(3, 3, {{7, "wide"}}, {{7, "high"}}) != 21 ||
        runs(2, 2, {{7, "high"}}, {{7, "wide"}}) != 22 || runs(2, 2, {{7, "high"}}, {{7, "close"}}) != 0)
        return "cameras of the scene on air";
    if (runs(2, 2, {{7, ""}}, {{7, "wide"}}) != 22 || runs(2, 2, {{7, "wide"}}, {{7, ""}}) != 21)
        return "a camera the timeline chooses fits only any";
    if (runs(2, 1, {{7, "wide"}}, {{7, "close"}}) != 20 || runs(1, 2, {{7, "wide"}}, {{7, "close"}}) != 10)
        return "between scenes, their own rule goes before the cameras'";
    if (runs(2, 1, {{7, "wide"}}, {{8, "close"}}) != 0 || runs(2, 1, {}, {{7, "wide"}}) != 0 ||
        runs(2, 1, {{7, "wide"}}, {{7, "wide"}, {7, "close"}}) != 0)
        return "a camera rule without a change of camera";
    table.enabled = false;
    if (runs(1, 2) != 0 || runs(1, 3) != 12 || runs(2, 2, {{7, "wide"}}, {{7, "close"}}) != 0)
        return "off, only the scenes' own overrides hold";
    return {};
}

std::string transition_rules()
{
    using engine::TransitionKind;
    engine::ActiveTransition stinger{.kind = TransitionKind::Stinger};
    stinger.point = 0.25f;
    const auto early = engine::transition_levels(stinger, 0.125), at = engine::transition_levels(stinger, 0.25),
               late = engine::transition_levels(stinger, 0.625);
    if (std::abs(early.out - 0.5f) > 1e-4f || early.in != 0.0f || at.out > 1e-4f || at.in > 1e-4f ||
        late.out != 0.0f || std::abs(late.in - 0.5f) > 1e-4f)
        return "a stinger does not fade out to its point and in after it";
    using Fade = std::remove_reference_t<decltype(stinger.audioFade)>;
    for (const Fade fade : {Fade::OutThenCut, Fade::CutThenIn}) {
        stinger.audioFade = fade;
        const double p = stinger.point;
        const auto before = engine::transition_levels(stinger, p * 0.5);
        const auto after = engine::transition_levels(stinger, p + (1.0 - p) * 0.5);
        const bool cutsIn = fade == Fade::OutThenCut;
        if (std::abs(before.out - (cutsIn ? 0.5f : 1.0f)) > 1e-4f || before.in != 0.0f || after.out != 0.0f ||
            std::abs(after.in - (cutsIn ? 1.0f : 0.5f)) > 1e-4f)
            return "a stinger's fade and cut are wrong";
    }
    stinger.audioFade = Fade::Crossfade;
    if (const auto l = engine::transition_levels(stinger, 0.25); std::abs(l.out - 0.75f) > 1e-4f || std::abs(l.in - 0.25f) > 1e-4f)
        return "a stinger's crossfade is not OBS's (even)";

    /* The styles hold for every kind but a cut, at its own point. */
    for (const TransitionKind of : {TransitionKind::Fade, TransitionKind::FadeColor, TransitionKind::Swipe,
                                    TransitionKind::Slide, TransitionKind::LumaWipe}) {
        const std::string name = engine::transition_kind_id(of);
        for (const Fade fade : {Fade::OutThenIn, Fade::Crossfade, Fade::OutThenCut, Fade::CutThenIn}) {
            const engine::ActiveTransition transition{.kind = of, .audioFade = fade};
            const auto before = engine::transition_levels(transition, 0.4), after = engine::transition_levels(transition, 0.6);
            const bool crossed = fade == Fade::Crossfade;
            if ((before.in > 0.0f) != crossed || (after.out > 0.0f) != crossed)
                return name + ": the wrong side of the point is heard";
            if ((before.out == 1.0f) != (fade == Fade::CutThenIn) || (after.in == 1.0f) != (fade == Fade::OutThenCut))
                return name + ": a cut is not a cut";
            if (before.both != 1.0f || after.both != 1.0f)
                return name + ": what both scenes have changes";
        }
    }
    /* A stinger's own times for its sound: silent a tenth after its start, and
     * back from a fifth before its video's end. */
    stinger.point = 0.5f;
    stinger.videoEnd = 0.9f;
    stinger.audioFade = Fade::OutThenIn;
    if (engine::transition_levels(stinger, 0.45).both != 1.0f)
        return "without a time for its sound, a stinger changes what both scenes have";
    stinger.audioIn = 0.1f;
    stinger.audioOut = 0.2f;
    /* out, in and both at a moment, -1: any */
    const auto is = [&stinger](double at, float out, float in, float both) {
        const auto l = engine::transition_levels(stinger, at);
        const auto same = [](float a, float b) { return b < 0 || std::abs(a - b) < 1e-3f; };
        return same(l.out, out) && same(l.in, in) && same(l.both, both);
    };
    if (!is(0, 1, 0, 1) || !is(0.05, 0.5f, 0, 0.5f) || !is(0.1, 0, 0, 0) || !is(0.5, 0, 0, 0) || !is(0.7, 0, 0, 0) ||
        !is(0.8, 0, 0.5f, 0.5f) || !is(0.9, 0, 1, 1) || !is(0.95, 0, 1, 1))
        return "a stinger's sound does not keep to its In and Out";
    stinger.audioFade = Fade::OutThenCut;
    if (!is(0.05, 0.5f, 0, -1) || !is(0.69, 0, 0, -1) || !is(0.71, 0, 1, -1))
        return "a timed fade out does not cut in at its Out";
    stinger.audioFade = Fade::CutThenIn;
    if (!is(0.09, 1, 0, -1) || !is(0.11, 0, 0, -1) || !is(0.8, 0, 0.5f, -1))
        return "a timed cut is not at its In";
    stinger.audioFade = Fade::Crossfade;
    if (!is(0.09, 1, 0, 1) || !is(0.4, 0.5f, 0.5f, 1) || !is(0.71, 0, 1, 1))
        return "a timed crossfade does not run from its In to its Out";
    /* Each side by itself: the other is as without them. */
    stinger.audioFade = Fade::OutThenIn;
    stinger.audioOut = 0;
    if (!is(0.05, 0.5f, 0, -1) || !is(0.3, 0, 0, 0) || !is(0.75, 0, 0.5f, 0.5f))
        return "with only an In, the sound does not come in from the point";
    stinger.audioIn = 0;
    stinger.audioOut = 0.2f;
    if (!is(0.25, 0.5f, 0, 0.5f) || !is(0.6, 0, 0, 0) || !is(0.8, 0, 0.5f, 0.5f))
        return "with only an Out, the sound does not go out to the point";
    /* Longer than the transition: they overlap, and nothing breaks. */
    stinger.audioIn = stinger.audioOut = 5.0f;
    if (!is(0, 1, 0, 1) || !is(0.45, 0.55f, 0.5f, 1) || !is(1, 0, 1, 1))
        return "an In and Out longer than the stinger are wrong";

    /* Every OBS luma wipe is built in and can be read. */
    for (const char *id : {"linear_h", "clock", "iris", "stripes", "stripes_h", "watercolor"}) {
        const engine::LumaWipeImage *image = engine::luma_wipe_image(engine::wipe_pattern_index(id));
        if (!image || image->width < 700 || image->luma.size() != std::size_t(image->width) * image->height)
            return std::string("the luma wipe ") + id + " cannot be read";
    }
    if (const engine::LumaWipeImage *linear = engine::luma_wipe_image(engine::wipe_pattern_index("linear_h"));
        !linear || std::abs(linear->sample(0.02f, 0.5f) - linear->sample(0.98f, 0.5f)) < 0.5f)
        return "Linear Horizontal does not go across";
    if (engine::luma_wipe_image(engine::wipe_pattern_index("left_to_right")))
        return "an older pattern has an image";

    TransitionKind kind;
    for (const auto &[id, want] : {std::pair{"fade_black", TransitionKind::FadeColor},
                                   std::pair{"wipe", TransitionKind::LumaWipe},
                                   std::pair{"stinger", TransitionKind::Stinger}})
        if (!engine::transition_kind_from_id(id, kind) || kind != want)
            return std::string("the saved kind ") + id + " is not understood";

    engine::RenderState state;
    state.transitionActive = true;
    state.transition.startSeconds = 10;
    state.transition.durationSeconds = 1;
    state.transition.manual = 0.3;
    if (state.transitionProgress(100) != 0.3)
        return "the T-bar does not hold the transition";
    state.blackTo = 1;
    state.blackStart = 5;
    state.blackSeconds = 2;
    if (state.black(5) != 0.0f || std::abs(state.black(6) - 0.5f) > 1e-4f || state.black(9) != 1.0f)
        return "fade to black does not take its time";

    engine::Layer layer;
    layer.visible = false;
    layer.changed = 20;
    if (layer.drawn(20.1))
        return "a layer without a hide transition stays";
    layer.hide = {engine::ItemTransition::Kind::Fade, engine::Direction::Left, 1000};
    if (!layer.drawn(20.5) || layer.drawn(21.5) || std::abs(layer.itemProgress(20.5) - 0.5) > 1e-6)
        return "a hide transition does not last its time";
    return {};
}

/* A steady sound through the real mixer; returns the last block's left and right. */
std::array<float, 2> mixed(const std::function<void(media::AudioChannel &)> &setUp, float left, float right,
                           float masterGain = 1.0f)
{
    auto input = std::make_shared<engine::MediaAudioInput>();
    const double now = media::now_seconds();
    std::vector<float> samples(std::size_t(media::kAudioRate) * media::kAudioChannels);
    for (std::size_t i = 0; i < samples.size(); i += 2) {
        samples[i] = left;
        samples[i + 1] = right;
    }
    input->pushSamples(samples.data(), media::kAudioRate, now - 0.2);
    media::AudioChannel channel;
    channel.id = "test";
    channel.input = input;
    setUp(channel);
    media::AudioMixer mixer;
    std::mutex mutex;
    std::array<float, 2> last{};
    const int id = mixer.addListener([&](const float *s, std::uint32_t frames, double) {
        std::lock_guard lock(mutex);
        last = {s[(frames - 1) * 2], s[(frames - 1) * 2 + 1]};
    });
    mixer.setMasterGain(masterGain);
    mixer.setChannels({channel});
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    mixer.removeListener(id);
    std::lock_guard lock(mutex);
    return last;
}

std::string mixer_mono_and_pan()
{
    const auto is = [](std::array<float, 2> got, float l, float r) {
        return std::abs(got[0] - l) < 2e-3f && std::abs(got[1] - r) < 2e-3f;
    };
    const auto text = [](const char *what, std::array<float, 2> got) {
        return std::string(what) + " gives " + std::to_string(got[0]) + ", " + std::to_string(got[1]);
    };
    auto got = mixed([](media::AudioChannel &) {}, 0.5f, 0.1f);
    if (!is(got, 0.5f, 0.1f))
        return text("no change", got);
    got = mixed([](media::AudioChannel &c) { c.mono = true; }, 0.5f, 0.1f);
    if (!is(got, 0.3f, 0.3f))
        return text("mono", got);
    got = mixed([](media::AudioChannel &c) { c.pan = -1.0f; }, 0.5f, 0.1f);
    if (!is(got, 0.5f, 0.0f))
        return text("pan left", got);
    got = mixed([](media::AudioChannel &c) { c.mono = true; c.pan = 1.0f; }, 0.5f, 0.1f);
    if (!is(got, 0.05f, 0.05f))
        return text("mono stays mono when panned", got);
    /* A quarter of the way into a transition. */
    got = mixed([](media::AudioChannel &c) {
        c.presence = std::make_shared<media::AudioPresence>();
        c.presence->program.set(media::now_seconds(), 0.25f);
    }, 0.4f, 0.4f);
    if (!is(got, 0.1f, 0.1f))
        return text("a level of 0.25", got);
    got = mixed([](media::AudioChannel &) {}, 0.5f, 0.1f, 0.5f);
    if (!is(got, 0.25f, 0.05f))
        return text("master at half", got);
    return {};
}

/* The master's filters: on every track (one unlike the master has its own),
 * the program taps and one that leaves a source out, but not on a tap of
 * chosen sources; before the master's volume; changed and removed live. */
std::string mixer_master_filters()
{
    const auto steady = [](float level) {
        auto input = std::make_shared<engine::MediaAudioInput>();
        const std::vector<float> samples(std::size_t(media::kAudioRate) * 3 * media::kAudioChannels, level);
        input->pushSamples(samples.data(), media::kAudioRate * 3, media::now_seconds() - 0.2);
        return input;
    };
    media::AudioChannel a, b;
    a.id = "1";
    a.input = steady(0.1f);
    b.id = "2";
    b.input = steady(0.2f);
    b.tracks = 1; /* on the first track only */
    media::AudioMixer mixer;
    std::mutex mutex;
    std::map<std::string, float> last;
    float jump = 0.0f;
    const auto keep = [&](const char *name) {
        return [&, name = std::string(name)](const float *s, std::uint32_t frames, double) {
            std::lock_guard lock(mutex);
            if (name == "track 1")
                for (std::uint32_t f = 1; f < frames; ++f)
                    jump = std::max(jump, std::abs(s[f * 2] - s[f * 2 - 2]));
            last[name] = s[(frames - 1) * 2];
        };
    };
    const int one = mixer.addListener(keep("track 1"), 0), two = mixer.addListener(keep("track 2"), 1),
              three = mixer.addListener(keep("track 3"), 2);
    media::AudioTapSpec without, only;
    without.exclude = {"1"};
    only.listedOnly = true;
    only.only = {"1"};
    const int program = mixer.addTap({}, keep("program")), minus = mixer.addTap(without, keep("without 1")),
              chosen = mixer.addTap(only, keep("only 1"));
    const auto gain = [](double db) {
        return std::vector<media::AudioFilterSpec>{{"gain", "gain", true, {{"db", db}}}};
    };
    mixer.setChannels({a, b});
    const auto check = [&](const char *when, float factor, float volume) -> std::string {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::lock_guard lock(mutex);
        const std::map<std::string, float> wanted{{"track 1", 0.3f * factor * volume}, {"track 2", 0.1f * factor * volume},
                                                  {"track 3", 0.1f * factor * volume}, {"program", 0.3f * factor * volume},
                                                  {"without 1", 0.2f * factor * volume}, {"only 1", 0.1f * volume}};
        for (const auto &[name, level] : wanted)
            if (std::abs(last[name] - level) > 2e-3f)
                return std::string(when) + ": " + name + " is " + std::to_string(last[name]) + ", not " +
                       std::to_string(level);
        return {};
    };
    std::string error = check("no filters", 1.0f, 1.0f);
    {
        std::lock_guard lock(mutex);
        jump = 0.0f; /* the start itself is a step */
    }
    if (error.empty()) {
        mixer.setMasterFilters(gain(-6.0206));
        error = check("-6 dB", 0.5f, 1.0f);
    }
    if (error.empty()) {
        mixer.setMasterFilters(gain(6.0206));
        error = check("changed to +6 dB", 2.0f, 1.0f);
    }
    if (error.empty()) {
        mixer.setMasterGain(0.5f);
        error = check("with the volume", 2.0f, 0.5f);
    }
    if (error.empty()) {
        a.tracks = 1; /* now track 2 has nothing, and one more routing */
        b.tracks = media::kAllAudioTracks;
        mixer.setChannels({a, b});
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        std::lock_guard lock(mutex);
        if (std::abs(last["track 2"] - 0.2f) > 2e-3f)
            error = "rerouted: track 2 is " + std::to_string(last["track 2"]);
        a.tracks = media::kAllAudioTracks;
        b.tracks = 1;
    }
    if (error.empty()) {
        mixer.setChannels({a, b});
        mixer.setMasterFilters({});
        error = check("removed", 1.0f, 0.5f);
    }
    for (const int id : {one, two, three})
        mixer.removeListener(id);
    for (const int id : {program, minus, chosen})
        mixer.removeTap(id);
    /* A step of 0.3 at once would be a click. */
    if (error.empty() && jump > 0.02f)
        error = "a change clicks: a step of " + std::to_string(jump);
    return error;
}

/* FLUX_TEST_ASIO names an installed ASIO driver (part of its name): it opens
 * and delivers sound. Skipped without it. */
std::string asio_device_captures()
{
    char wanted[256] = {};
    std::size_t length = 0;
    for (const auto &device : media::list_asio_devices())
        std::printf("  %s\n", device.name.c_str());
    if (getenv_s(&length, wanted, sizeof wanted, "FLUX_TEST_ASIO") != 0 || length == 0)
        return {};
    for (const auto &device : media::list_asio_devices()) {
        if (device.name.find(wanted) == std::string::npos)
            continue;
        media::AsioInput pair(device.id, "1-2"), one(device.id, "1");
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        const double now = media::now_seconds();
        std::vector<float> block(48000 * 2);
        pair.read(now - 1.1, 48000, block.data());
        const double level = rms(block, 0);
        std::printf("  %s: %s, %.1f dB\n", device.name.c_str(), pair.status().c_str(), 20 * std::log10(level + 1e-9));
        const auto stats = pair.stats();
        std::printf("  %llu samples, %llu resyncs, error %.1f ms\n", static_cast<unsigned long long>(stats.frames),
                    static_cast<unsigned long long>(stats.resyncs), stats.maxError * 1000);
        if (pair.monoSound() || !one.monoSound())
            return "one input is mono, a pair is not";
        if (stats.frames < 48000 || one.stats().frames < 48000)
            return pair.status();
        return {};
    }
    return "no such ASIO driver";
}

/* ---- plugins: the SDK's example (sdk/examples/example-plugin.c) ---- */

std::string plugin_loads_and_registers()
{
    auto &plugins = engine::PluginManager::instance();
    plugins.loadFolder(FLUX_TEST_PLUGIN_DIR);
    /* A DLL that is not a plugin is refused, with the reason. */
    const std::filesystem::path other = std::filesystem::temp_directory_path() / "flux-plugin-test";
    std::filesystem::create_directories(other);
    std::error_code ec;
    std::filesystem::copy_file("C:/Windows/System32/version.dll", other / "not-a-plugin.dll",
                               std::filesystem::copy_options::overwrite_existing, ec);
    /* One the user turned off is listed, and its DLL is left alone. */
    std::filesystem::copy_file("C:/Windows/System32/version.dll", other / "turned-off.dll",
                               std::filesystem::copy_options::overwrite_existing, ec);
    plugins.setDisabled({"Turned-Off"});
    plugins.loadFolder(other.string());
    plugins.setDisabled({});
    std::filesystem::remove_all(other, ec);

    bool example = false, refused = false, off = false;
    for (const auto &p : plugins.plugins()) {
        std::printf("  %s: %s %s\n", p.name.c_str(), p.loaded ? "loaded" : "not loaded", p.error.c_str());
        example |= p.name == "flux-example-plugin" && p.loaded && p.offers.size() == 5 && p.title == "Example" &&
                   p.icon == "variable" && p.version == "1.0";
        off |= p.name == "turned-off" && !p.loaded && p.disabled && p.error.empty();
        refused |= p.name == "not-a-plugin" && !p.loaded && p.error.find("flux_plugin_load") != std::string::npos;
    }
    if (!example)
        return "the example did not load with its name and five offers";
    if (!refused)
        return "a DLL that is not a plugin was not refused";
    if (!off || GetModuleHandleW(L"turned-off.dll"))
        return "a plugin that is turned off was loaded";
    if (!media::audio_filter_kind_known("com.flux.example.tremolo"))
        return "the tremolo filter is not known";
    if (!plugins.hasSourceKind("com.flux.example.plasma"))
        return "the plasma source is not known";
    return {};
}

std::string plugin_audio_filter_runs()
{
    /* Tremolo at 2 Hz, full depth, on a steady signal: it swings from 1 to 0. */
    std::vector<float> in(std::size_t(media::kAudioRate) * media::kAudioChannels, 0.5f);
    const auto out = run_filter("com.flux.example.tremolo", {{"rate", 2.0}, {"depth", 100.0}}, in);
    const auto [lo, hi] = std::minmax_element(out.begin(), out.end());
    std::printf("  tremolo: %.3f to %.3f\n", *lo, *hi);
    if (*lo > 0.01f || *hi < 0.49f)
        return "no swing";
    return {};
}

std::string plugin_source_pushes_pictures()
{
    engine::PluginSource source("com.flux.example.plasma", {{"plugin", "com.flux.example.plasma"}});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::printf("  status: %s, %zu queued, audio %s\n", source.status().c_str(), source.queued(),
                source.audio() ? "yes" : "no");
    if (source.queued() < 3)
        return "too few pictures";
    if (!source.audio())
        return "no sound";
    engine::PluginSource missing("com.example.nothing", {});
    if (missing.status().find("not installed") == std::string::npos)
        return "a missing plugin's source does not say so: " + missing.status();
    return {};
}

std::string plugin_automations()
{
    auto &plugins = engine::PluginManager::instance();
    const std::string dll = "flux-example-plugin";
    if (plugins.automations().size() != 2 || !plugins.hasAutomation(dll, "counter", false) ||
        plugins.hasAutomation(dll, "counter", true) || plugins.hasAutomation("nobody", "counter", false))
        return "the condition and the action are not told apart";
    const auto fields = plugins.describeAutomation(dll, "count", true, {});
    if (fields.size() != 1 || fields[0].key != "count" || fields[0].type != FLUX_FIELD_NUMBER || fields[0].value != "1")
        return "the action does not describe its number";
    int looks = 0;
    engine::PluginAppServices services;
    services.automationChanged = [&looks] { ++looks; };
    plugins.setAppServices(services);
    if (plugins.testAutomation(dll, "counter", {{"count", "3"}}))
        return "the condition is true from the start";
    plugins.runAutomation(dll, "count", {{"count", "2"}});
    if (plugins.testAutomation(dll, "counter", {{"count", "3"}}))
        return "true at 2 of 3";
    plugins.runAutomation(dll, "count", {{"count", "1"}});
    plugins.setAppServices({});
    if (!plugins.testAutomation(dll, "counter", {{"count", "3"}}) || looks != 2)
        return "not true at 3, or the host was not told";
    if (plugins.testAutomation("nobody", "counter", {}))
        return "a missing plugin's condition is true";
    return {};
}

std::string plugin_vendor_requests()
{
    auto &plugins = engine::PluginManager::instance();
    std::string response, comment;
    bool found = false;
    const bool ok = plugins.callVendor("example", "Ping", "{}", response, comment, found);
    std::printf("  Ping: %s\n", response.c_str());
    if (!ok || !found || response.find("\"pong\": true") == std::string::npos)
        return "Ping failed";
    std::string event;
    plugins.setVendorEventSink([&event](const std::string &v, const std::string &t, const std::string &j) { event = v + " " + t + " " + j; });
    plugins.callVendor("example", "Announce", "{}", response, comment, found);
    plugins.setVendorEventSink({});
    if (event.find("example Announced") != 0)
        return "no VendorEvent: " + event;
    if (plugins.callVendor("example", "Nope", "{}", response, comment, found) || comment.empty())
        return "an unknown request did not fail with a comment";
    plugins.callVendor("nobody", "Ping", "{}", response, comment, found);
    if (found)
        return "an unknown vendor was found";
    return {};
}


/* The largest |x[n] - 2x[n-1] + x[n-2]| over frames [from, to) of the left
 * channel: a click is a jump far above a sine's own curvature. */
double max_curvature(const std::vector<float> &s, std::size_t from, std::size_t to)
{
    double most = 0;
    for (std::size_t f = std::max<std::size_t>(from, 2); f < to; ++f) {
        const std::size_t i = f * media::kAudioChannels;
        most = std::max(most, std::abs(double(s[i]) - 2.0 * s[i - 2] + s[i - 4]));
    }
    return most;
}

/* A setting changed while sound plays must not click: each filter takes new
 * values in place and moves to them smoothly. (Before, every step built a new
 * chain from silence.) A 1 kHz sine; new values at block 20; the curvature
 * around the change may not exceed 1.5 times the larger steady one. */
std::string filter_changes_do_not_click()
{
    const std::size_t block = media::kAudioBlock;
    const std::size_t blocks = 60, change = 20;
    std::vector<float> in(blocks * block * media::kAudioChannels);
    for (std::size_t f = 0; f < blocks * block; ++f) {
        const float v = 0.4f * float(std::sin(2.0 * 3.14159265358979 * 1000.0 * double(f) / media::kAudioRate));
        in[f * 2] = v;
        in[f * 2 + 1] = v;
    }
    struct Case {
        const char *kind;
        std::map<std::string, double> before, after;
    };
    const std::vector<Case> cases = {
        {"gain", {{"db", 0.0}}, {{"db", -12.0}}},
        {"compressor", {{"threshold_db", -18.0}}, {{"threshold_db", -30.0}, {"ratio", 4.0}, {"output_db", 6.0}}},
        {"limiter", {{"threshold_db", -6.0}}, {{"threshold_db", -14.0}}},
        {"expander", {{"threshold_db", -40.0}}, {{"threshold_db", -3.0}, {"ratio", 4.0}}},
        {"eq3", {}, {{"low_db", 12.0}, {"mid_db", -9.0}, {"high_db", 6.0}}},
        {"noise_gate", {}, {{"open_db", -20.0}, {"close_db", -24.0}}},
        {"noise_suppress", {}, {{"mix", 0.3}}},
        {"noise_suppress_speex", {}, {{"suppress_db", -50.0}}},
    };
    std::string error;
    for (const Case &c : cases) {
        double ratios[2];
        for (int rebuild = 0; rebuild < 2; ++rebuild) {
            std::vector<float> out = in;
            std::vector<media::AudioFilterSpec> specs{{c.kind, c.kind, true, c.before}};
            auto chain = std::make_unique<media::AudioFilterChain>(specs);
            for (std::size_t b = 0; b < blocks; ++b) {
                if (b == change) {
                    specs[0].values = c.after;
                    if (rebuild)
                        chain = std::make_unique<media::AudioFilterChain>(specs);
                    else if (chain->canUpdate(specs))
                        chain->update(specs);
                    else
                        return std::string(c.kind) + ": cannot take new values in place";
                }
                chain->process(out.data() + b * block * media::kAudioChannels, std::uint32_t(block));
            }
            const double steady = std::max(max_curvature(out, 10 * block, change * block),
                                           max_curvature(out, 40 * block, blocks * block));
            const double around = max_curvature(out, change * block - 8, (change + 4) * block);
            ratios[rebuild] = around / std::max(1e-9, steady);
        }
        std::printf("  %s: %.2f (a new chain: %.2f)\n", c.kind, ratios[0], ratios[1]);
        if (ratios[0] > 1.5)
            error += std::string(error.empty() ? "" : ", ") + c.kind + " clicks";
    }
    return error;
}
/* A camera's sound is held back by a delay that moves a little with every
 * picture. It must come out whole (no skipped or repeated samples, which are
 * heard as a hoarseness) and still follow the delay. */
class SyntheticInput final : public media::AudioInput {
public:
    /* clock: how fast the device's clock runs against the media clock. */
    SyntheticInput(std::function<float(double)> wave, double clock) : m_wave(std::move(wave)), m_clock(clock) {}
    std::string status() const override { return {}; }
    void upTo(double time)
    {
        std::vector<float> packet(480 * media::kAudioChannels);
        for (; double(m_frames) / media::kAudioRate / m_clock < time; m_frames += 480) {
            for (std::size_t f = 0; f < 480; ++f)
                packet[f * 2] = packet[f * 2 + 1] = m_wave(double(m_frames + std::int64_t(f)) / media::kAudioRate);
            push(packet.data(), 480, double(m_frames) / media::kAudioRate / m_clock);
        }
    }

private:
    std::function<float(double)> m_wave;
    double m_clock;
    std::int64_t m_frames = 0;
};

std::string camera_sound_follows_its_delay_whole()
{
    constexpr double kTone = 1000.0, kTwoPi = 6.28318530717958647692;
    const auto sine = [](double t) { return float(0.5 * std::cos(kTwoPi * kTone * t)); };
    const auto ramp = [](double t) { return float(t / 40.0); };
    struct Case {
        const char *name;
        double clock;
        double decay; /* seconds a picture */
        double late;  /* one picture a second raises the delay by this */
        double jumpAt, jump;
    };
    const Case cases[] = {
        {"steady", 1.0, 0, 0, 0, 0},
        {"decaying", 1.0, 0.00005, 0, 0, 0},
        {"decaying, late pictures", 1.0, 0.00005, 0.002, 0, 0},
        {"device clock 80 ppm fast", 1.00008, 0, 0, 0, 0},
        {"device clock 80 ppm slow", 0.99992, 0, 0, 0, 0},
        {"offset moved by 100 ms", 1.0, 0, 0, 10.0, 0.1},
    };
    constexpr double kBlock = double(media::kAudioBlock) / media::kAudioRate;
    const double steadyCurvature = 0.5 * std::pow(kTwoPi * kTone / media::kAudioRate, 2);
    std::string error;
    for (const Case &c : cases) {
        double curvature = 0, worstLag = 0;
        std::size_t silent = 0;
        for (const bool tone : {true, false}) {
            auto input = std::make_shared<SyntheticInput>(tone ? std::function<float(double)>(sine) : ramp, c.clock);
            double latency = 0.090;
            media::DelayedInput delayed(input, [&] { return latency; });
            std::vector<float> block(media::kAudioBlock * 2), all;
            std::int64_t picture = 0;
            for (int b = 10; b < 1400; ++b) { /* 30 s */
                const double start = b * kBlock, now = start + kBlock + 0.06;
                input->upTo(now);
                for (; double(picture) * 0.04 < now; ++picture) {
                    latency = std::max(0.030, latency - c.decay);
                    if (c.late > 0 && picture % 25 == 0)
                        latency += c.late;
                }
                if (c.jumpAt > 0)
                    latency = start < c.jumpAt ? 0.090 : 0.090 + c.jump;
                delayed.read(start, media::kAudioBlock, block.data());
                const bool settled = b > 20 && (c.jumpAt == 0 || std::abs(start - c.jumpAt) > 0.3);
                if (tone) {
                    all.insert(all.end(), block.begin(), block.end());
                } else if (settled) {
                    const double lag = start - double(block[0]) * 40.0 / c.clock - latency;
                    worstLag = std::max(worstLag, std::abs(lag));
                }
            }
            if (!tone)
                continue;
            const std::size_t frames = all.size() / 2;
            const std::size_t jump = c.jumpAt > 0 ? std::size_t((c.jumpAt / kBlock - 10) * media::kAudioBlock) : frames;
            curvature = max_curvature(all, 10 * media::kAudioBlock, std::min(frames, jump));
            if (jump < frames)
                curvature = std::max(curvature, max_curvature(all, jump + 15 * media::kAudioBlock, frames));
            for (std::size_t f = 10 * media::kAudioBlock; f < frames; ++f)
                silent += all[f * 2] == 0.0f && all[f * 2 + 1] == 0.0f;
        }
        std::printf("  %s: curvature %.2f of the tone's, furthest from its delay %.1f ms, %zu silent samples\n", c.name,
                    curvature / steadyCurvature, worstLag * 1000, silent);
        const bool jumps = c.jumpAt > 0;
        if (curvature > 1.05 * steadyCurvature || worstLag > 0.007 || (!jumps && silent > 0))
            error += std::string(error.empty() ? "" : ", ") + c.name;
    }
    return error;
}

/* A camera that opens but gives no pictures (a virtual one nothing sends to)
 * closes at once all the same. FLUX_TEST_SILENT_CAMERA: its name. */
std::string camera_without_pictures_closes()
{
    char name[256] = {};
    std::size_t length = 0;
    if (getenv_s(&length, name, sizeof name, "FLUX_TEST_SILENT_CAMERA") != 0 || length == 0)
        return {};
    engine::D3D12Context context;
    auto camera = std::make_unique<engine::CameraSource>(context, name);
    std::this_thread::sleep_for(std::chrono::seconds(3));
    std::printf("  %s: %s\n", name, camera->status().c_str());
    const double begin = media::now_seconds();
    std::atomic<bool> closed{false};
    std::thread closing([&] { camera.reset(); closed = true; });
    while (!closed && media::now_seconds() - begin < 5)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const double took = media::now_seconds() - begin;
    if (took >= 5) {
        std::printf("FAIL camera without pictures closes: still open after 5 s\n");
        std::fflush(stdout);
        std::_Exit(1);
    }
    closing.join();
    std::printf("  closed in %.2f s\n", took);
    return {};
}

/* A real camera and its own sound, read as the mixer reads it: pictures at
 * their rate, no holes in the sound. FLUX_TEST_CAMERA: the camera's name;
 * FLUX_TEST_CAMERA_SECONDS: for how long (30). */
std::string camera_and_its_sound_run_together()
{
    char name[256] = {}, text[32] = {};
    std::size_t length = 0;
    if (getenv_s(&length, name, sizeof name, "FLUX_TEST_CAMERA") != 0 || length == 0)
        return {};
    double seconds = 30;
    if (getenv_s(&length, text, sizeof text, "FLUX_TEST_CAMERA_SECONDS") == 0 && length > 0)
        seconds = std::atof(text);
    engine::D3D12Context context;
    engine::CameraSource camera(context, name);
    const double opening = media::now_seconds();
    while (!camera.audio()->hasSound() || camera.audio()->stats().frames < 48000) {
        if (media::now_seconds() - opening > 15)
            return "did not open: " + camera.status() + "; sound: " + camera.audio()->status();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    std::vector<float> block(media::kAudioBlock * 2);
    const double begin = media::now_seconds();
    double at = begin - 0.06, report = begin + 10;
    std::size_t holes = 0, run = 0, silent = 0;
    int unhealthy = 0;
    while (media::now_seconds() - begin < seconds) {
        while (media::now_seconds() - 0.06 < at + double(media::kAudioBlock) / media::kAudioRate)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        camera.audio()->read(at, media::kAudioBlock, block.data());
        at += double(media::kAudioBlock) / media::kAudioRate;
        for (std::size_t f = 0; f < media::kAudioBlock && at - begin > 1; ++f) {
            if (block[f * 2] != 0.0f || block[f * 2 + 1] != 0.0f)
                run = 0;
            else if (++silent, ++run == 24)
                ++holes;
        }
        if (media::now_seconds() < report)
            continue;
        report += 10;
        const auto health = camera.health();
        unhealthy += health.level != engine::HealthLevel::Ok;
        std::printf("  %.0f s: %s, %zu holes, %.1f s silent, %llu resyncs %s\n", media::now_seconds() - begin, camera.status().c_str(),
                    holes, double(silent) / media::kAudioRate, static_cast<unsigned long long>(camera.audio()->stats().resyncs), health.message.c_str());
        std::fflush(stdout);
        if (silent > 5 * media::kAudioRate) /* stalled: no need to wait for the end */
            break;
    }
    if (holes)
        return std::to_string(holes) + " holes in the sound, " + std::to_string(double(silent) / media::kAudioRate) + " s silent";
    return unhealthy ? "the pictures did not come at their rate" : "";
}

/* A source nothing draws goes on delivering. What it queued must not pile up
 * (4K: 12 MB a picture), nor be thrown away all at once, on the render
 * thread, when it is drawn again: that cost missed frames. */
std::string hidden_source_keeps_few_pictures()
{
    class Hidden final : public engine::QueuedVideoSource {
    public:
        engine::SourceKind kind() const override { return engine::SourceKind::Media; }
        std::string status() const override { return {}; }
        void deliver(double time)
        {
            engine::QueuedFrame frame;
            frame.format = engine::QueuedFrame::Format::Nv12;
            frame.width = 3840;
            frame.height = 2160;
            frame.time = time;
            frame.data = takeBuffer(3840u * 2160 * 3 / 2);
            submitFrame(std::move(frame));
        }
        void dropAll() { clearFrames(); }
    };
    Hidden source;
    const double now = media::now_seconds();
    source.deliver(0); /* a first picture shown while waiting */
    for (int i = -100; i < 25; ++i) /* 4 s nobody drew, 1 s ahead of the clock */
        source.deliver(now + i * 0.04);
    const std::size_t queued = source.queued();
    const double begin = media::now_seconds();
    source.dropAll();
    std::printf("  %zu of 126 pictures queued; dropping them took %.1f ms\n", queued, (media::now_seconds() - begin) * 1000);
    if (queued < 26)
        return "pictures still to be shown were dropped";
    if (queued > 40)
        return "pictures nobody will see pile up";
    /* Only pictures ahead of the clock: all kept. */
    for (int i = 1; i <= 50; ++i)
        source.deliver(media::now_seconds() + 5 + i * 0.04);
    return source.queued() == 50 ? "" : "waiting pictures were dropped";
}

std::string projector_timer_rules()
{
    using namespace flux::broadcaster::timers;
    if (duration(-3) != "00:00:00" || duration(3725.9) != "01:02:05")
        return "duration text";
    if (periodic_warning(0, 900, 5) || !periodic_warning(900, 900, 5) || !periodic_warning(904, 900, 5) ||
        periodic_warning(905, 900, 5) || periodic_warning(900, 0, 5))
        return "periodic warning";
    std::vector<MediaSource> sources(3);
    sources[0] = {"cued", false, true, false, 0, 10};
    sources[1] = {"paused", true, false, false, 1, 10};
    sources[2] = {"playing", true, false, true, 2, 10};
    if (timed_source(sources, false) != 2)
        return "the playing source on the program wins";
    sources.pop_back();
    if (timed_source(sources, false) != 1)
        return "then the one on the program";
    if (timed_source(sources, true) != -1)
        return "only playing";
    sources.pop_back();
    if (timed_source(sources, false) != 0)
        return "then the preview";
    if (timed_source({}, false) != -1)
        return "no source, nothing timed";
    return {};
}
/* A PGS stream of one white box, shown from 1 s to 3 s. */
std::string pgs_stream()
{
    std::string out;
    const auto be = [](std::string &to, std::uint32_t value, int bytes) {
        for (int i = bytes - 1; i >= 0; --i)
            to.push_back(char((value >> (8 * i)) & 0xFF));
    };
    const auto segment = [&](double seconds, int type, const std::string &data) {
        out += "PG";
        be(out, std::uint32_t(seconds * 90000), 4);
        be(out, 0, 4);
        be(out, std::uint32_t(type), 1);
        be(out, std::uint32_t(data.size()), 2);
        out += data;
    };
    const auto composition = [&](int number, bool shown) {
        std::string data;
        be(data, 1920, 2);
        be(data, 1080, 2);
        be(data, 0x10, 1);
        be(data, std::uint32_t(number), 2);
        be(data, shown ? 0x80 : 0, 1);
        be(data, 0, 2);
        be(data, shown ? 1 : 0, 1);
        if (shown) {
            be(data, 0, 2);
            be(data, 0, 2);
            be(data, 900, 2); /* x */
            be(data, 950, 2); /* y */
        }
        return data;
    };
    std::string window, palette, object, rle;
    be(window, 1, 1);
    be(window, 0, 1);
    be(window, 900, 2);
    be(window, 950, 2);
    be(window, 40, 2);
    be(window, 10, 2);
    be(palette, 0, 2);
    for (const int value : {1, 235, 128, 128, 255}) /* index, Y, Cr, Cb, A */
        be(palette, std::uint32_t(value), 1);
    for (int line = 0; line < 10; ++line)
        for (const int value : {0, 0x80 | 40, 1, 0, 0}) /* 40 of colour 1, end of line */
            be(rle, std::uint32_t(value), 1);
    be(object, 0, 2);
    be(object, 0, 1);
    be(object, 0xC0, 1);
    be(object, std::uint32_t(rle.size() + 4), 3);
    be(object, 40, 2);
    be(object, 10, 2);
    object += rle;
    segment(1, 0x16, composition(0, true));
    segment(1, 0x17, window);
    segment(1, 0x14, palette);
    segment(1, 0x15, object);
    segment(1, 0x80, {});
    segment(3, 0x16, composition(1, false));
    segment(3, 0x17, window);
    segment(3, 0x80, {});
    return out;
}

/* Tracks inside a container: FFmpeg takes a subtitle file as one with a
 * single track. */
std::string subtitle_tracks_read()
{
    using namespace flux::broadcaster::engine;
    const auto folder = std::filesystem::temp_directory_path();
    const auto read = [&](const char *name, const std::string &bytes, std::shared_ptr<SubtitleTrack> &track) {
        const std::filesystem::path file = folder / name;
        std::ofstream(file, std::ios::binary) << bytes;
        EmbeddedSubtitles embedded;
        const bool ok = embedded.open(file.string(), nullptr) && embedded.automatic() == 1 && embedded.choose(1);
        for (int i = 0; ok && i < 1000 && embedded.read(16); ++i) {
        }
        track = ok ? embedded.track() : nullptr;
        embedded.close();
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        return ok;
    };
    std::shared_ptr<SubtitleTrack> text, picture;
    if (!read("flux-embedded.srt", "1\n00:00:01,000 --> 00:00:02,500\n<i>one</i>\ntwo\n\n2\n00:00:03,000 --> "
                                   "00:00:04,000\nthree\n", text))
        return "a text track could not be opened";
    if (text->segments.size() != 2 || text->segments[0].text != L"one\ntwo" || text->segments[0].spans.empty() ||
        !text->segments[0].spans[0].italic || std::abs(text->segments[0].end - 2.5) > 0.01)
        return "the text track's lines differ";
    if (!read("flux-embedded.sup", pgs_stream(), picture))
        return "a PGS track could not be opened";
    /* The reader counts from the file's first timestamp: here the line's. */
    if (picture->segments.size() != 1 || !picture->segments[0].picture ||
        std::abs(picture->segments[0].end - picture->segments[0].start - 2.0) > 0.05)
        return "the PGS line is wrong";
    const auto drawn = draw_subtitle(picture->segments[0], {}, 960, 540);
    if (!drawn || drawn->width != 20 || drawn->height != 5 || drawn->x != 450 || drawn->y != 475 ||
        drawn->pixels[3] != 255 || drawn->pixels[0] < 240)
        return "the PGS picture is drawn wrong";
    return {};
}

} // namespace

std::string teleprompter_rules()
{
    namespace rules = flux::broadcaster::teleprompter;
    std::string name;
    if (!rules::is_marker("  #Marker  Intro \r", &name) || name != "Intro")
        return "marker line not read";
    if (!rules::is_marker("#marker", &name) || !name.empty())
        return "marker without a name not read";
    if (rules::is_marker("say #marker", &name) || rules::is_marker("#mark", &name))
        return "a text line taken for a marker";
    const std::vector<double> markers{0, 300, 600};
    if (rules::next_marker(markers, 0) != 300 || rules::next_marker(markers, 600) != 600)
        return "next marker wrong";
    if (rules::previous_marker(markers, 600) != 300 || rules::previous_marker(markers, 305) != 0)
        return "previous marker wrong";

    using Action = rules::MicGate::Action;
    rules::MicGate gate;
    if (gate.update(false, true, true, 1.0, 0.0) != Action::Pause || !gate.holding())
        return "microphone off did not pause";
    if (gate.update(true, false, true, 1.0, 5.0) != Action::None ||
        gate.update(true, false, true, 1.0, 5.5) != Action::None)
        return "resumed before the delay";
    if (gate.update(true, false, true, 1.0, 6.1) != Action::Play || gate.holding())
        return "did not resume";
    gate.play_by_hand();
    if (gate.update(false, true, true, 1.0, 7.0) != Action::None)
        return "paused what was played by hand";
    gate.update(true, true, true, 1.0, 8.0);
    if (gate.update(false, true, true, 1.0, 9.0) != Action::Pause)
        return "the override outlived the microphone coming back";
    gate.pause_by_hand();
    if (gate.update(true, false, true, 0.0, 10.0) != Action::None)
        return "resumed after a pause by hand";
    return {};
}

std::string monitoring_routes()
{
    using flux::broadcaster::media::monitor_route;
    const std::vector<std::string> ids{"mon1", "mon2", "mon3"};
    const std::vector<std::string> devices{"speakers", "phones", "speakers"};
    auto route = monitor_route(ids, devices, "", "");
    if (route.selected != 1u || route.allowed != 3u)
        return "no choice is not the first device";
    route = monitor_route(ids, devices, "mon2", "");
    if (route.selected != 2u)
        return "the second device not chosen";
    route = monitor_route(ids, devices, "mon1,mon3", "");
    if (route.selected != 1u)
        return "two entries for one device doubled";
    route = monitor_route(ids, devices, "mon1,mon2", "speakers");
    if (route.selected != 2u || route.allowed != 2u)
        return "desktop audio fed back into its own device";
    if (monitor_route(ids, devices, "-", "").selected != 0u || monitor_route(ids, devices, "mon4", "").selected != 0u)
        return "a device that is not asked for was chosen";
    return {};
}

/* FrameCadence: jittery stamps of a live source come out as an even grid, a
 * dropped picture is one lost frame and not a slower source, and a restart
 * begins again. The cadence of a 20.4 fps source on a 60 fps canvas has no
 * pictures held for 4 ticks. */
std::string frame_cadence_evens_jitter()
{
    using flux::broadcaster::engine::FrameCadence;
    const double period = 0.0490835;
    unsigned seed = 12345;
    const auto jitter = [&] {
        seed = seed * 1664525u + 1013904223u;
        return (double(seed >> 8) / double(1 << 24) - 0.5) * 0.003; /* +-1.5 ms */
    };

    FrameCadence cadence;
    std::vector<double> raw, even;
    for (int i = 0; i < 600; ++i) {
        raw.push_back(10.0 + i * period + jitter());
        even.push_back(cadence.regularize(raw.back()));
    }
    double worst = 0, spread = 0;
    for (std::size_t i = 100; i < even.size(); ++i) {
        worst = std::max(worst, std::abs(even[i] - raw[i]));
        spread = std::max(spread, std::abs(even[i] - even[i - 1] - period));
        if (even[i] <= even[i - 1])
            return "times do not increase";
    }
    if (worst > 0.004)
        return "smoothed times stray from the stamps by " + std::to_string(worst * 1000) + " ms";
    if (spread > 0.0003)
        return "smoothed spacing still jitters by " + std::to_string(spread * 1000) + " ms";
    if (std::abs(cadence.period() - period) > 0.00005)
        return "period not found: " + std::to_string(cadence.period() * 1000) + " ms";

    /* The newest picture at or before each 60 Hz tick, held for how many ticks. */
    const auto longestHold = [](const std::vector<double> &times) {
        int longest = 0, run = 0;
        long last = -1;
        for (int n = 0;; ++n) {
            const double tick = times[100] + 0.0123 + n / 60.0;
            if (tick > times.back())
                break;
            long newest = -1;
            for (std::size_t i = 0; i < times.size(); ++i)
                if (times[i] <= tick)
                    newest = long(i);
            run = newest == last ? run + 1 : 1;
            last = newest;
            longest = std::max(longest, run);
        }
        return longest;
    };
    if (longestHold(even) > 3)
        return "a picture is held for " + std::to_string(longestHold(even)) + " ticks";

    /* One lost picture: the next one stays on the grid. */
    FrameCadence lossy;
    double before = 0, after = 0;
    for (int i = 0; i < 300; ++i) {
        if (i == 200)
            continue;
        const double e = lossy.regularize(5.0 + i * period + jitter());
        if (i == 199)
            before = e;
        if (i == 201)
            after = e;
    }
    if (std::abs((after - before) - 2 * period) > 0.001)
        return "a dropped picture changed the rate";

    /* A restarted sender (clock far behind) and a long stall start a new grid. */
    FrameCadence restart;
    for (int i = 0; i < 100; ++i)
        restart.regularize(50.0 + i * period);
    double t = 0;
    for (int i = 0; i < 40; ++i)
        t = restart.regularize(3.0 + i * 0.04);
    if (std::abs(t - (3.0 + 39 * 0.04)) > 0.001 || std::abs(restart.period() - 0.04) > 0.0005)
        return "a restarted stream did not start a new grid";
    double u = 0;
    for (int i = 0; i < 40; ++i)
        u = restart.regularize(20.0 + i * 0.04);
    if (std::abs(u - (20.0 + 39 * 0.04)) > 0.001)
        return "a stall did not start a new grid";
    return {};
}

/* FramePicker: pictures at the canvas's rate that fall due right at the ticks
 * are shown one a tick, also while the phase drifts through the edge; other
 * rates keep their pictures. */
std::string frame_picker_holds_at_the_edge()
{
    using flux::broadcaster::engine::FramePicker;
    const auto run = [](double fps, double phase, double drift, int &repeats, int &skips) {
        const double period = 1.0 / fps, tick = 1.0 / 25.0;
        unsigned seed = 99;
        std::vector<double> due;
        for (int i = 0; i < int(fps * 130); ++i) {
            seed = seed * 1664525u + 1013904223u;
            const double jitter = (double(seed >> 8) / double(1 << 24) - 0.5) * 0.002;
            due.push_back(i * period * (1.0 + drift) + phase + jitter);
        }
        FramePicker picker;
        long last = -1;
        repeats = skips = 0;
        const long step = std::lround(fps / 25.0);
        for (int k = 25; k < 3000; ++k) {
            const double now = k * tick, latest = now - picker.leastAge(period);
            long chosen = -1;
            for (long i = std::max(0L, last); i < long(due.size()) && due[i] <= latest + 0.01; ++i)
                if (due[i] <= latest)
                    chosen = i;
            if (chosen < 0)
                chosen = last;
            picker.shown(now - due[std::size_t(std::max(0L, chosen))], period);
            if (last >= 0 && k > 50) {
                repeats += chosen - last < step;
                skips += chosen - last > step;
            }
            last = chosen;
        }
    };
    int repeats = 0, skips = 0;
    for (const double fps : {25.0, 50.0})
        for (int phase = 0; phase < 40; phase += 2) {
            run(fps, phase / 1000.0, 0, repeats, skips);
            if (repeats + skips > 2)
                return std::to_string(int(fps)) + " fps at phase " + std::to_string(phase) + " ms: " +
                       std::to_string(repeats) + " repeats, " + std::to_string(skips) + " skips";
        }
    /* A clock 0.05% off drifts 60 ms in two minutes: one or two real slips. */
    for (const double drift : {0.0005, -0.0005}) {
        run(25, 0.001, drift, repeats, skips);
        if (repeats + skips > 4)
            return "drifting: " + std::to_string(repeats) + " repeats, " + std::to_string(skips) + " skips";
    }
    run(30, 0.001, 0, repeats, skips);
    if (repeats > 2 || std::abs(skips - 590) > 8)
        return "30 fps: " + std::to_string(repeats) + " repeats, " + std::to_string(skips) + " skips";
    return {};
}

/* FrameHealth: a source that gives fewer pictures than its mode claims, loses
 * them, or stops, is told apart from one that delivers evenly. */
std::string frame_health_judges_delivery()
{
    using flux::broadcaster::engine::FrameHealth;
    using flux::broadcaster::engine::HealthLevel;
    const auto feed = [](FrameHealth &health, double fps, double seconds, double lossEvery = 0) {
        double last = 0;
        for (int i = 0; i * (1.0 / fps) < seconds; ++i) {
            if (lossEvery > 0 && i % int(lossEvery) == 0 && i > 0)
                continue;
            last = 100.0 + i / fps;
            health.frame(last);
        }
        return last;
    };

    FrameHealth good;
    good.configure("test", 25, "the port");
    double now = feed(good, 25, 8);
    if (good.health(now).level != HealthLevel::Ok)
        return "a steady 25 fps was not ok: " + good.health(now).message;

    FrameHealth slow;
    slow.configure("test", 25, "the port");
    now = feed(slow, 20.4, 8);
    const auto slowHealth = slow.health(now);
    if (slowHealth.level != HealthLevel::Bad || slowHealth.message.find("20.4 of 25 fps") == std::string::npos ||
        slowHealth.message.find("the port") == std::string::npos)
        return "20.4 of 25 fps not reported: " + slowHealth.message;

    FrameHealth lossy;
    lossy.configure("test", 0, "");
    now = feed(lossy, 30, 8, 5);
    if (lossy.health(now).level == HealthLevel::Ok)
        return "one picture in five lost was not noticed";

    FrameHealth stopped;
    stopped.configure("test", 25, "");
    now = feed(stopped, 25, 6);
    if (stopped.health(now + 3).level != HealthLevel::Bad)
        return "a source that went quiet was not reported";
    stopped.reset();
    if (stopped.health(now + 3).level != HealthLevel::Ok)
        return "a reset source still reported a fault";

    FrameHealth fresh;
    fresh.configure("test", 25, "");
    now = feed(fresh, 10, 1.0);
    if (fresh.health(now).level != HealthLevel::Ok)
        return "judged before enough pictures arrived";

    /* What keeps a virtual set off the ray tracer. */
    using flux::broadcaster::engine::ray_tracing_problem;
    if (!ray_tracing_problem(0, "Floor").empty())
        return "a ray traced set has a problem";
    if (ray_tracing_problem(1, "Floor") != "No ray tracing: \"Floor\" has a matte")
        return "a matte in a set: \"" + ray_tracing_problem(1, "Floor") + "\"";
    if (ray_tracing_problem(99, "Floor") != "No ray tracing")
        return "a reason of a newer Graphics was not told";
    return {};
}

/* An OpenEXR file (uncompressed floats, no alpha) decodes to sRGB. */
std::string exr_image_decodes()
{
    const int w = 4, h = 2;
    std::string file("\x76\x2f\x31\x01", 4);
    const auto put = [&](const void *data, std::size_t size) { file.append(static_cast<const char *>(data), size); };
    const auto put_int = [&](std::int32_t v) { put(&v, 4); };
    const auto attribute = [&](const char *name, const char *type, const std::string &data) {
        file.append(name).push_back('\0');
        file.append(type).push_back('\0');
        put_int(std::int32_t(data.size()));
        file += data;
    };
    put_int(2);
    std::string channels;
    for (const char *name : {"B", "G", "R"}) {
        channels.append(name).push_back('\0');
        const std::int32_t type = 2; /* float */
        channels.append(reinterpret_cast<const char *>(&type), 4);
        channels.append("\0\0\0\0", 4);
        const std::int32_t sampling[2] = {1, 1};
        channels.append(reinterpret_cast<const char *>(sampling), 8);
    }
    channels.push_back('\0');
    attribute("channels", "chlist", channels);
    attribute("compression", "compression", std::string(1, '\0'));
    const std::int32_t box[4] = {0, 0, w - 1, h - 1};
    const std::string window(reinterpret_cast<const char *>(box), 16);
    attribute("dataWindow", "box2i", window);
    attribute("displayWindow", "box2i", window);
    attribute("lineOrder", "lineOrder", std::string(1, '\0'));
    const float one = 1.0f, zero[2] = {0, 0};
    attribute("pixelAspectRatio", "float", std::string(reinterpret_cast<const char *>(&one), 4));
    attribute("screenWindowCenter", "v2f", std::string(reinterpret_cast<const char *>(zero), 8));
    attribute("screenWindowWidth", "float", std::string(reinterpret_cast<const char *>(&one), 4));
    file.push_back('\0');
    const std::int64_t rowBytes = 8 + 3 * 4 * w;
    std::int64_t offset = std::int64_t(file.size()) + 8 * h;
    for (int y = 0; y < h; ++y) {
        put(&offset, 8);
        offset += rowBytes;
    }
    for (int y = 0; y < h; ++y) {
        put_int(y);
        put_int(3 * 4 * w);
        /* Linear: red 1.0, green 0.25, blue 0.5 (channels B, G, R). */
        for (const float value : {0.5f, 0.25f, 1.0f})
            for (int x = 0; x < w; ++x)
                put(&value, 4);
    }
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "flux-broadcaster-test.exr";
    {
        FILE *out = std::fopen(path.string().c_str(), "wb");
        if (!out)
            return "cannot write the test file";
        std::fwrite(file.data(), 1, file.size(), out);
        std::fclose(out);
    }
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0, height = 0;
    std::string error;
    const bool ok = engine::decode_image_file(path.string(), pixels, width, height, error);
    std::filesystem::remove(path);
    if (!ok)
        return "not decoded: " + error;
    if (width != 4 || height != 2 || pixels.size() != 32)
        return "wrong size";
    /* sRGB of 0.5, 0.25 and 1.0: 188, 137 and 255 (BGRA). */
    if (std::abs(int(pixels[0]) - 188) > 2 || std::abs(int(pixels[1]) - 137) > 2 || pixels[2] != 255 || pixels[3] != 255)
        return "wrong colour " + std::to_string(pixels[0]) + "," + std::to_string(pixels[1]) + "," + std::to_string(pixels[2]);
    return {};
}

/* A queue wait whose signal comes late: the report names it, and the
 * engine goes on once it comes. */
std::string gpu_stall_names_the_missing_signal()
{
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    const std::filesystem::path log = std::filesystem::path(temp) / L"flux-broadcaster-gpu.log";
    std::error_code ec;
    const std::uintmax_t before = std::filesystem::exists(log, ec) ? std::filesystem::file_size(log, ec) : 0;

    engine::D3D12Context context;
    context.setStallReportSeconds(0.2);
    Microsoft::WRL::ComPtr<ID3D12Fence> late;
    if (FAILED(context.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&late))))
        return "no fence";
    context.beginFrame();
    context.waitOnQueue(late.Get(), 1, "the test producer");
    context.endFrame();
    std::thread signal([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        late->Signal(1);
    });
    const double begin = media::now_seconds();
    context.waitForGpu();
    const double waited = media::now_seconds() - begin;
    signal.join();
    if (waited < 0.5)
        return "did not wait";

    std::ifstream file(log, std::ios::binary);
    file.seekg(std::streamoff(before));
    const std::string written{std::istreambuf_iterator<char>(file), {}};
    for (const char *part : {"GPU stall", "the test producer: value 1, signalled 0  <-- MISSING", "the GPU went on"})
        if (written.find(part) == std::string::npos)
            return std::string("the log lacks '") + part + "': " + written;

    /* The interface's signal that never comes: the engine signals it itself. */
    context.beginFrame();
    context.waitOnQueue(late.Get(), 2, "the test interface", true);
    context.endFrame();
    context.waitForGpu();
    if (late->GetCompletedValue() < 2)
        return "a releasable wait was not released";
    return {};
}

std::string background_log_writes_and_starts_over()
{
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "flux-background-log-test.log";
    const std::filesystem::path old = file.string() + ".old";
    std::filesystem::remove(file);
    std::filesystem::remove(old);
    const auto read = [](const std::filesystem::path &path) {
        std::ifstream in(path);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    {
        flux::broadcaster::engine::BackgroundLog log(file.string());
        log.add("one\n");
        log.add("two\n");
    } /* closing writes what is queued */
    if (!(read(file) == "one\ntwo\n"))
        return "the lines are written in order: not so";
    std::ofstream(file, std::ios::app) << std::string(6u << 20, 'x');
    {
        flux::broadcaster::engine::BackgroundLog log(file.string());
        log.add("three\n");
    }
    if (!(read(file) == "three\n"))
        return "a large file starts over: not so";
    if (!(std::filesystem::file_size(old) > (5u << 20)))
        return "the one before is kept: not so";
    std::filesystem::remove(file);
    std::filesystem::remove(old);
    return {};
}

/* A window that never says it has read a picture (its queue stuck) holds back
 * only the windows' pictures: the engine goes on at its rate. */
std::string engine_does_not_wait_for_windows()
{
    using Microsoft::WRL::ComPtr;
    engine::Engine engine;
    engine.start();
    ID3D12Device *device = engine.context().device();
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> gate;
    D3D12_COMMAND_QUEUE_DESC desc{};
    if (FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue))) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate))))
        return "no queue";
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    queue->Wait(gate.Get(), 1);
    const auto before = engine.stats();
    for (int i = 0; i < 200; ++i) {
        const auto picture = engine.latest(engine::EngineOutput::Program, 0);
        engine.beginInterfaceRead(picture.slot, 0);
        engine.completeInterfaceReads(0, queue.Get());
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const auto stuck = engine.stats();
    gate->Signal(1);
    const auto held = engine.latest(engine::EngineOutput::Program, 0).fenceValue;
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const auto after = engine.latest(engine::EngineOutput::Program, 0).fenceValue;
    engine.stop();
    const auto drawn = stuck.frames - before.frames;
    if (drawn < 100)
        return "only " + std::to_string(drawn) + " frames while the window was stuck";
    if (stuck.lateFrames - before.lateFrames > 5)
        return std::to_string(stuck.lateFrames - before.lateFrames) + " frames lost";
    if (held == after)
        return "the monitor did not go on after the window came back";
    return {};
}

std::string connection_quality_rules()
{
    using media::MuxerState;
    const auto level = [](double congestion, double sinceDrop, double sinceReconnect) {
        return media::connection_quality(MuxerState::Active, congestion, sinceDrop, sinceReconnect);
    };
    if (level(0.0, 1e9, 1e9) != 4 || level(0.1, 1e9, 1e9) != 3 || level(0.3, 1e9, 1e9) != 2 ||
        level(0.6, 1e9, 1e9) != 1)
        return "congestion";
    if (level(0.0, 5.0, 1e9) != 1 || level(0.0, 1e9, 5.0) != 2)
        return "recent trouble";
    if (media::connection_quality(MuxerState::Reconnecting, 0, 1e9, 1e9) != 0 ||
        media::connection_quality(MuxerState::Connecting, 0, 1e9, 1e9) != -1)
        return "states";
    return {};
}

/* Nothing listens: the output gives up as its settings say. */
std::string stream_gives_up_as_told()
{
    for (const bool reconnect : {false, true}) {
        media::MuxerSettings target;
        target.url = "rtmp://127.0.0.1:1/live/none";
        target.format = "flv";
        target.network = true;
        target.reconnect = reconnect;
        target.maxRetries = 2;
        target.retrySeconds = 1;
        target.timeoutSeconds = 3;
        media::StreamInfo video, audio;
        video.type = media::MediaType::Video;
        audio.type = media::MediaType::Audio;
        const double begin = media::now_seconds();
        media::Muxer muxer(target, video, {audio}, {});
        while (muxer.stats().state != media::MuxerState::Failed && media::now_seconds() - begin < 30)
            Sleep(50);
        if (muxer.stats().state != media::MuxerState::Failed)
            return reconnect ? "still trying after its attempts" : "tried again though told not to";
        /* Two waits of a second come before giving up. */
        if (reconnect && media::now_seconds() - begin < 2.0)
            return "gave up without waiting";
    }
    return {};
}

/* A virtual set camera's clock: once, loop and bounce, forwards and
 * backwards; and the operator's adjustment of the camera. */
std::string camera_clock_rules()
{
    using flux::render::CameraClock;
    std::string error;
    const auto at = [&](const char *what, const CameraClock &clock, double now, double wanted, bool backwards) {
        bool back = false;
        const double got = clock.position(now, &back);
        if (std::abs(got - wanted) > 1e-9 || back != backwards)
            error += std::string(what) + " is at " + std::to_string(got) + (back ? " backwards; " : " forwards; ");
    };
    using Mode = CameraClock::Mode;
    CameraClock once{true, Mode::Once, 100, 0, 1, 10};
    at("once", once, 104, 4, false);
    at("once, later", once, 130, 10, false);
    if (!once.playing(104) || once.playing(130) || !once.ended(130))
        error += "once does not end; ";
    CameraClock reverse{true, Mode::Once, 100, 10, -2, 10};
    at("reverse at double speed", reverse, 103, 4, true);
    at("reverse, later", reverse, 130, 0, true);
    if (!reverse.ended(130))
        error += "reverse does not end; ";
    CameraClock loop{true, Mode::Loop, 100, 8, 1, 10};
    at("loop", loop, 105, 3, false);
    CameraClock back{true, Mode::Loop, 100, 2, -1, 10};
    at("loop in reverse", back, 105, 7, true);
    if (loop.ended(1000) || !loop.playing(1000))
        error += "loop ends; ";
    CameraClock bounce{true, Mode::Bounce, 100, 0, 1, 10};
    at("bounce out", bounce, 106, 6, false);
    at("bounce back", bounce, 113, 7, true);
    at("bounce again", bounce, 123, 3, false);
    CameraClock held{true, Mode::Loop, 100, 6, 0, 10};
    at("held", held, 500, 6, false);
    if (held.playing(500))
        error += "held plays; ";

    /* As another process sees it (the Graphics renderer, on QPC): the same place. */
    const double started = media::now_seconds();
    CameraClock shared{true, Mode::Once, media::shared_seconds(started), 0, 1, 10};
    const double other = double(media::qpc_now()) / double(media::qpc_frequency());
    if (std::abs(shared.position(other + 4) - 4) > 0.05)
        error += "another process sees it at " + std::to_string(shared.position(other + 4)) + "; ";

    flux::render::Camera camera;
    camera.eye = {0, 1.5f, 4};
    camera.target = {0, 1.5f, 0};
    camera.aperture = 0.05f;
    camera.focusDistance = 4;
    flux::render::CameraAdjust by;
    by.right = 1;
    by.forward = 2;
    by.blur = 0.5f;
    const auto moved = flux::render::adjusted(camera, by);
    if (std::abs(moved.eye.x - 1) > 1e-4 || std::abs(moved.eye.z - 2) > 1e-4 || std::abs(moved.aperture - 0.025f) > 1e-6 ||
        std::abs(moved.focusDistance - 2) > 1e-4)
        error += "the camera is not moved as asked; ";
    return error;
}

/* How a layer lies on the canvas: fitted, at its scale when the source
 * changes size, and in each kind of bounding box. */
std::string layer_bounds_rules()
{
    using namespace flux::broadcaster::engine;
    std::string error;
    const Canvas canvas{1920, 1080, 60};
    const auto is = [&error](const char *what, const LayerTransform &t, float x, float y, float w, float h) {
        if (std::abs(t.x - x) > 0.05f || std::abs(t.y - y) > 0.05f || std::abs(t.width - w) > 0.05f ||
            std::abs(t.height - h) > 0.05f)
            error += std::string(what) + " at " + std::to_string(t.x) + "," + std::to_string(t.y) + " " +
                     std::to_string(t.width) + "x" + std::to_string(t.height) + "; ";
    };
    LayerTransform t;
    is("fitted", content_transform(canvas, 1000, 1000, t), 420, 0, 1080, 1080);
    t.cropLeft = 500;
    is("fitted and cropped", content_transform(canvas, 1000, 1000, t), 690, 0, 540, 1080);

    t = LayerTransform{};
    t.fit = false;
    t.x = 100, t.y = 50, t.width = 400, t.height = 200;
    is("a rectangle of old", content_transform(canvas, 1000, 1000, t), 100, 50, 400, 200);
    t.forWidth = 800, t.forHeight = 400;
    is("at its scale", content_transform(canvas, 1600, 400, t), 100, 50, 800, 200);
    /* Turned by 90 degrees its top left corner is at the right (400, -50). */
    t.rotation = 90;
    is("turned, its corner in place", content_transform(canvas, 1600, 400, t), -100, 250, 800, 200);

    t = LayerTransform{};
    t.fit = false;
    t.x = 100, t.y = 100, t.width = 400, t.height = 400;
    const auto in = [&](LayerBounds bounds, int align) {
        t.bounds = bounds;
        t.boundsAlign = align;
        return content_transform(canvas, 800, 400, t);
    };
    is("stretch", in(LayerBounds::Stretch, 4), 100, 100, 400, 400);
    is("inner", in(LayerBounds::ScaleInner, 4), 100, 200, 400, 200);
    is("inner, top", in(LayerBounds::ScaleInner, 0), 100, 100, 400, 200);
    is("outer", in(LayerBounds::ScaleOuter, 4), -100, 100, 800, 400);
    is("outer, left", in(LayerBounds::ScaleOuter, 3), 100, 100, 800, 400);
    is("to width", in(LayerBounds::ScaleToWidth, 8), 100, 300, 400, 200);
    is("to height", in(LayerBounds::ScaleToHeight, 4), -100, 100, 800, 400);
    is("maximum size", content_transform(canvas, 100, 50, (t.bounds = LayerBounds::MaxOnly, t)), 250, 275, 100, 50);
    t.boundsCrop = true;
    const LayerTransform cut = in(LayerBounds::ScaleOuter, 3);
    is("outer, cut", cut, 100, 100, 400, 400);
    if (cut.cropLeft != 0 || std::abs(cut.cropRight - 400) > 0.05f)
        error += "the wrong side is cut; ";
    /* Turned with the box: at its top becomes at its right. */
    t.boundsCrop = false;
    t.rotation = 90;
    is("turned in the box", in(LayerBounds::ScaleInner, 1), 200, 200, 400, 200);
    return error;
}

std::string encoding_profile_rules()
{
    const auto &profiles = media::builtin_encoding_profiles();
    std::map<std::string, int> ids;
    for (const media::EncodingProfile &p : profiles) {
        if (++ids[p.id] > 1)
            return "two profiles named " + p.id;
        media::EncodingSettings s{p.width,   p.height, p.codec,           p.color,       p.rateControl,
                                  p.bitrate, p.cq,     p.preset,          p.keyframeSeconds, p.audioBitrate};
        if (!media::profile_matches(p, s, 1920, 1080, 30))
            return p.id + " does not match its own settings";
        /* The canvas's rate picks the bitrate. */
        s.bitrate = media::profile_bitrate(p, 60);
        if (!media::profile_matches(p, s, 1920, 1080, 60))
            return p.id + " does not match itself at 60 fps";
        /* A portrait source turns a landscape size. */
        int width = 0, height = 0;
        media::profile_size(p, 1080, 1920, width, height);
        if (width > height)
            return p.id + " is landscape on a portrait source";
    }
    if (media::platform_of_server("rtmps://a.rtmp.youtube.com:443/live2") != "youtube" ||
        media::platform_of_server("rtmp://live.twitch.tv/app") != "twitch" ||
        media::platform_of_server("rtmp://notyoutube.com/youtube.com") != "" ||
        media::platform_of_server("srt://user@my.server:9000?streamid=twitch.tv") != "")
        return "wrong platform of a server";
    return {};
}

std::string encoding_profile_suggestions()
{
    const auto &profiles = media::builtin_encoding_profiles();
    const auto first = [&](double upload, std::vector<std::string> platforms, int width = 1920, int height = 1080,
                           int fps = 60) {
        media::ProfileRequest request;
        request.uploadKbps = upload;
        request.canvasWidth = width;
        request.canvasHeight = height;
        request.fps = fps;
        request.platforms = std::move(platforms);
        const auto found = media::suggest_encoding_profiles(profiles, request);
        return found.empty() ? std::string("none")
                             : profiles[std::size_t(found.front().index)].id +
                                   (found.front().needsFps ? "@" + std::to_string(found.front().needsFps) : "");
    };
    const std::vector<std::pair<std::string, std::string>> cases = {
        {first(100000, {"youtube"}), "youtube-1080p"},
        {first(100000, {"twitch"}), "twitch-1080p"},
        {first(100000, {""}), "1080p"},
        {first(100000, {"youtube"}, 3840, 2160), "youtube-2160p-hevc"},
        /* Two streams share the upload: 14 Mb/s is 4.9 for each. */
        {first(14000, {"youtube", "twitch"}), "720p"}, /* two platforms: the generic one */
        {first(5000, {""}), "480p"},
        {first(5000, {""}, 1920, 1080, 30), "720p"},
        {first(1500, {""}), "360p@30"},
        {first(500, {""}), "none"},
        {first(20000, {""}, 1080, 1920, 30), "vertical-1080p"},
        {first(100000, {""}, 640, 360), "360p"},
    };
    for (std::size_t i = 0; i < cases.size(); ++i)
        if (cases[i].first != cases[i].second)
            return "case " + std::to_string(i) + ": " + cases[i].first + " instead of " + cases[i].second;
    return {};
}

/* Every encoder of this computer, on every GPU, with each of its codecs:
 * two seconds of frames give packets that start with a keyframe.
 * FLUX_BROADCASTER_TEST_DUMP=<folder> keeps each stream, to check with
 * ffprobe. */
std::string every_video_encoder_encodes()
{
    engine::D3D12Context context;
    engine::ComPtr<ID3D12Fence> fence;
    if (FAILED(context.device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
        return "no fence";
    std::uint64_t value = 0;
    const char *dump = std::getenv("FLUX_BROADCASTER_TEST_DUMP");
    std::string problems;
    int number = 0;
    for (const media::VideoEncoderChoice &choice : media::video_encoder_choices()) {
        for (const std::string &codec : choice.codecs) {
            const std::string what = choice.id + " " + codec + (choice.gpuName.empty() ? "" : " on " + choice.gpuName);
            media::VideoEncoderSettings settings;
            settings.encoder = choice.id;
            settings.gpu = choice.gpu;
            settings.codec = codec;
            settings.bitrateKbps = 4000;
            settings.width = 1280;
            settings.height = 720;
            settings.fpsNum = 30;
            std::mutex mutex;
            std::vector<media::PacketPtr> packets;
            std::string name;
            try {
                auto encoder = media::create_video_encoder(context, settings, [&](const media::PacketPtr &p) {
                    std::lock_guard lock(mutex);
                    packets.push_back(p);
                });
                name = encoder->name();
                if (encoder->info().extradata.empty())
                    problems += what + ": no stream headers; ";
                for (int frame = 0; frame < 60; ++frame) {
                    /* Five late ticks: no picture for them. */
                    if (frame >= 20 && frame < 25)
                        continue;
                    if (encoder->beginFrame(frame / 30.0)) {
                        context.queue()->Signal(fence.Get(), ++value);
                        encoder->endFrame(fence.Get(), value);
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                const media::VideoEncoderStats stats = encoder->stats();
                encoder.reset();
                std::printf("    %s (%s): %zu packets, %.2f ms, %lld bytes, %llu skipped, %llu repeated\n", what.c_str(),
                            name.c_str(), packets.size(), stats.encodeMs, static_cast<long long>(stats.bytes),
                            static_cast<unsigned long long>(stats.skipped),
                            static_cast<unsigned long long>(stats.repeated));
                if (stats.repeated < 5)
                    problems += what + ": the gap was not filled; ";
                for (std::size_t i = 0; i < packets.size(); ++i)
                    if (packets[i]->pts != std::int64_t(i)) {
                        problems += what + ": a gap before picture " + std::to_string(i) + "; ";
                        break;
                    }
            } catch (const std::exception &e) {
                problems += what + ": " + e.what() + "; ";
                continue;
            }
            if (packets.size() < 50)
                problems += what + ": only " + std::to_string(packets.size()) + " packets; ";
            else if (!packets.front()->keyframe)
                problems += what + ": does not start with a keyframe; ";
            if (dump) {
                const std::string path = std::string(dump) + "/" + std::to_string(number++) + "-" + choice.id + "." +
                                         (codec == "av1" ? "obu" : codec);
                if (std::FILE *file = std::fopen(path.c_str(), "wb")) {
                    for (const auto &packet : packets)
                        std::fwrite(packet->data.data(), 1, packet->data.size(), file);
                    std::fclose(file);
                }
            }
        }
    }
    return problems;
}

std::string subtitle_files_read()
{
    using namespace flux::broadcaster::engine;
    std::string error;
    const auto read = [&](const char *name, const std::string &bytes, const std::string &encoding = "auto") {
        return parse_subtitles(bytes, name, encoding, 25.0, error);
    };
    const auto srt = read("a.srt", "1\r\n00:00:01,000 --> 00:00:03,500\r\n<i>one</i>\r\ntwo\r\n\r\n"
                                   "2\r\n00:00:03,000 --> 00:00:04,000\r\nthree\r\n");
    if (!srt || srt->format != "SubRip" || srt->segments.size() != 3)
        return "SubRip: " + error;
    if (srt->segments[0].text != L"one\ntwo" || srt->segments[0].spans.size() != 1 || !srt->segments[0].spans[0].italic)
        return "SubRip text or italics";
    if (srt->segments[1].text != L"one\ntwo\nthree" || srt->at(3.2) != 1 || srt->at(0.5) != -1 || srt->at(4.0) != -1)
        return "overlapping cues";
    const auto vtt = read("a.vtt", "WEBVTT\n\nNOTE x\n\n00:01.000 --> 00:02.000 align:start\nA &amp; B\n");
    if (!vtt || vtt->format != "WebVTT" || vtt->segments[0].text != L"A & B")
        return "WebVTT: " + error;
    const auto ass = read("a.ass", "[Script Info]\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, "
                                   "MarginR, MarginV, Effect, Text\nDialogue: 0,0:00:01.00,0:00:02.00,D,,0,0,0,,"
                                   "{\\an8\\c&H0000FF&}red, comma\\Nnext\n");
    if (!ass || ass->segments[0].text != L"red, comma\nnext" || ass->segments[0].spans.empty() ||
        ass->segments[0].spans[0].color != 0xFFFF0000u)
        return "SubStation: " + error;
    const auto micro = read("a.sub", "{25}{50}first|second\n");
    if (!micro || micro->format != "MicroDVD" || micro->segments[0].start != 1.0 ||
        micro->segments[0].text != L"first\nsecond")
        return "MicroDVD: " + error;
    const auto viewer = read("a.sub", "00:00:01.00,00:00:02.00\nx[br]y\n\n");
    if (!viewer || viewer->format != "SubViewer" || viewer->segments[0].text != L"x\ny")
        return "SubViewer: " + error;
    const auto mpl = read("a.txt", "[10][20]/x|y\n");
    if (!mpl || mpl->format != "MPL2" || mpl->segments[0].start != 1.0)
        return "MPL2: " + error;
    const auto sami = read("a.smi", "<SAMI><BODY><SYNC Start=1000><P Class=ENCC>hello<br>there\n"
                                    "<SYNC Start=2000><P Class=ENCC>&nbsp;</BODY></SAMI>");
    if (!sami || sami->segments.size() != 1 || sami->segments[0].text != L"hello\nthere")
        return "SAMI: " + error;
    /* "Kalimera" in Windows-1253, found by itself and by name. */
    const std::string greek = "1\n00:00:01,000 --> 00:00:02,000\n\xCA\xE1\xEB\xE7\xEC\xDD\xF1\xE1 "
                              "\xF3\xE1\xF2 \xEA\xE1\xEB\xDE\n";
    const auto named = read("g.srt", greek, "1253");
    const auto found = read("g.srt", greek);
    if (!named || !found || named->segments[0].text.compare(0, 2, L"\x039A\x03B1") != 0 ||
        (GetACP() == 1252 && found->segments[0].text != named->segments[0].text))
        return "Greek encoding";

    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "flux-subtitle-test";
    fs::create_directories(folder);
    for (const char *name : {"film.mp4", "film.en.srt", "film.el.srt", "other.srt"})
        std::ofstream(folder / name) << "1\n00:00:01,000 --> 00:00:02,000\nx\n";
    const auto beside = [&] {
        const std::u8string path = (folder / "film.mp4").u8string();
        const std::string file = find_subtitle_file({path.begin(), path.end()});
        return fs::path(std::u8string(file.begin(), file.end())).filename().string();
    };
    const std::string greekFirst = beside();
    std::ofstream(folder / "film.srt") << "x";
    const std::string exact = beside();
    fs::remove_all(folder);
    if (greekFirst != "film.el.srt" || exact != "film.srt")
        return "the file beside the video: " + greekFirst + ", " + exact;

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SubtitleSettings settings;
    settings.box = settings.shadow = true;
    const auto picture = draw_subtitle(srt->segments[0], settings, 1280, 720);
    if (SUCCEEDED(com))
        CoUninitialize();
    if (!picture || std::all_of(picture->pixels.begin(), picture->pixels.end(), [](std::uint8_t v) { return v == 0; }))
        return "nothing drawn";
    if (picture->y < 360 || picture->y + int(picture->height) > 725 || picture->x + int(picture->width) / 2 < 600 ||
        picture->x + int(picture->width) / 2 > 680)
        return "drawn in the wrong place";
    return {};
}

int main(int argc, char **argv)
{
    const std::vector<std::pair<const char *, std::function<std::string()>>> tests = {
        {"every video encoder encodes", every_video_encoder_encodes},
        {"noise suppression reduces noise", noise_suppression_reduces_noise},
        {"noise suppression delay is 10 ms", noise_suppression_delay_is_10ms},
        {"filter changes do not click", filter_changes_do_not_click},
        {"camera sound follows its delay whole", camera_sound_follows_its_delay_whole},
        {"camera and its sound run together", camera_and_its_sound_run_together},
        {"hidden source keeps few pictures", hidden_source_keeps_few_pictures},
        {"media source decodes on the GPU", media_source_decodes_on_gpu},
        {"media source waits for the transition", media_source_waits_for_the_transition},
        {"media source waits for the window", media_source_waits_for_the_window},
        {"audio cut does not thump", audio_cut_does_not_thump},
        {"media source starts at the transition point", media_source_starts_at_the_transition_point},
        {"media source plays until it is gone", media_source_plays_until_it_is_gone},
        {"media source is held for an editor", media_source_is_held_for_an_editor},
        {"media source plays after a paused seek", media_source_plays_after_a_paused_seek},
        {"media section plays from In to Out", media_section_plays_from_in_to_out},
        {"media playlist changes on air", media_playlist_changes_on_air},
        {"media section waits for the program", media_section_waits_for_the_program},
        {"camera mode rules", camera_mode_rules},
        {"camera without pictures closes", camera_without_pictures_closes},
        {"media source plays decoded from memory", media_source_plays_decoded_from_memory},
        {"media source leaves out a stream", media_source_leaves_out_a_stream},
        {"media source holds and closes", media_source_holds_and_closes},
        {"media sound is continuous", media_sound_is_continuous},
        {"media settings change in place", media_settings_change_in_place},
        {"transition sound follows the picture", transition_sound_follows_the_picture},
        {"transition rules", transition_rules},
        {"transition table rules", transition_table_rules},
        {"background log writes and starts over", background_log_writes_and_starts_over},
        {"engine does not wait for windows", engine_does_not_wait_for_windows},
        {"connection quality rules", connection_quality_rules},
        {"encoding profile rules", encoding_profile_rules},
        {"encoding profile suggestions", encoding_profile_suggestions},
        {"stream gives up as told", stream_gives_up_as_told},
        {"mixer mono and pan", mixer_mono_and_pan},
        {"mixer master filters", mixer_master_filters},
        {"projector timer rules", projector_timer_rules},
        {"teleprompter rules", teleprompter_rules},
        {"monitoring device routing", monitoring_routes},
        {"frame cadence evens jitter", frame_cadence_evens_jitter},
        {"frame picker holds at the edge", frame_picker_holds_at_the_edge},
        {"frame health judges delivery", frame_health_judges_delivery},
        {"ASIO device captures", asio_device_captures},
        {"plugin loads and registers", plugin_loads_and_registers},
        {"plugin audio filter runs", plugin_audio_filter_runs},
        {"plugin source pushes pictures", plugin_source_pushes_pictures},
        {"plugin automations", plugin_automations},
        {"plugin vendor requests", plugin_vendor_requests},
        {"OpenEXR image decodes", exr_image_decodes},
        {"virtual set camera clock rules", camera_clock_rules},
        {"layer bounds rules", layer_bounds_rules},
        {"subtitle files read and drawn", subtitle_files_read},
        {"subtitle tracks inside a file read", subtitle_tracks_read},
        {"GPU stall names the missing signal", gpu_stall_names_the_missing_signal},
    };
    int failed = 0;
    for (const auto &[name, test] : tests) {
        /* Parts of names given: only those. */
        if (argc > 1 && std::none_of(argv + 1, argv + argc, [name = std::string(name)](const char *part) {
                return name.find(part) != std::string::npos;
            }))
            continue;
        const std::string error = test();
        std::printf("%s %s%s%s\n", error.empty() ? "PASS" : "FAIL", name, error.empty() ? "" : ": ", error.c_str());
        failed += error.empty() ? 0 : 1;
    }
    return failed == 0 ? 0 : 1;
}
