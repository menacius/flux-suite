#include "check.h"

#include "core/audio/audio-cache.h"
#include "core/audio/loudness.h"
#include "core/audio/audio-mix.h"
#include "core/model/edit.h"
#include "core/model/multicam.h"
#include "core/montage/montage.h"

#include "engine/media/vst3-host.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace flux::vision;
using namespace flux::vision::edit;

namespace {

QTemporaryDir *g_folder = nullptr;

/* A float WAV of what `value` says for each sample and channel. */
QString wav(const QString &name, int seconds, const std::function<float(int, int)> &value, int rate = 48000, int channels = 2)
{
    const QString path = g_folder->filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return path;
    QDataStream out(&file);
    out.setByteOrder(QDataStream::LittleEndian);
    out.setFloatingPointPrecision(QDataStream::SinglePrecision);
    const quint32 frames = quint32(seconds * rate), bytes = frames * quint32(channels) * 4;
    out.writeRawData("RIFF", 4);
    out << quint32(36 + bytes);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(3) << quint16(channels) << quint32(rate) << quint32(rate * channels * 4) << quint16(channels * 4) << quint16(32);
    out.writeRawData("data", 4);
    out << bytes;
    for (quint32 i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c)
            out << value(int(i), c);
    return path;
}
/* Left says which sample it is; right is the same, negative. */
QString ramp()
{
    static const QString path = wav("ramp.wav", 10, [](int i, int c) { return float(i) / 480000.0f * (c ? -1 : 1); });
    return path;
}
QString steady()
{
    static const QString path = wav("steady.wav", 10, [](int, int) { return 0.5f; });
    return path;
}

struct Mix {
    Project project;
    std::shared_ptr<AudioCache> cache = std::make_shared<AudioCache>(g_folder->filePath("cache"));
    AudioMix mixer{cache};
    Mix()
    {
        project.sequences.append(make_sequence(project, "Main", 320, 180, {25, 1}, 1, 3));
        project.current = project.sequences.first().id;
    }
    Sequence &q() { return *project.active(); }
    Track &a(int n) { return q().tracks[1 + n]; }
    Clip *put(int track, const QString &path, qint64 start, qint64 length, double in = 0)
    {
        if (!project.item(path)) {
            MediaItem item;
            item.id = item.path = path;
            item.audio = true;
            item.duration = 10;
            project.media.append(item);
        }
        Clip clip;
        clip.media = path;
        clip.start = start;
        clip.length = length;
        clip.in = in;
        return q().clip(*place(project, q(), {{a(track).id, clip}}, false).begin());
    }
    std::vector<float> get(std::int64_t from, int frames)
    {
        std::vector<float> out(std::size_t(frames) * 2);
        mixer.mix(project, project.current, from, frames, out.data(), true);
        return out;
    }
};

} // namespace

TEST(cache_keeps_every_sample)
{
    Mix m;
    const SoundPtr sound = m.cache->wait(ramp());
    CHECK(sound != nullptr);
    if (!sound)
        return;
    CHECK_NEAR(double(sound->frames()), 480000, kPeakFrames);
    for (int i : {0, 1, 1000, 479999})
        CHECK_NEAR(sound->data()[i * 2], i / 480000.0, 1e-6);
    float out[8];
    sound->read(-2, 4, out);
    CHECK_EQ(out[0], 0);
    CHECK_NEAR(out[7], -1 / 480000.0, 1e-7);
    CHECK_NEAR(sound->peaks()[100].high[0] / 32767.0, (100 * 256 + 255) / 480000.0, 1e-4);
    QString error;
    CHECK(!m.cache->wait(g_folder->filePath("none.wav"), &error));
    CHECK(!error.isEmpty());
    /* Another rate: the same time. */
    const SoundPtr slow = m.cache->wait(
        wav("slow.wav", 4, [](int i, int) { return float(std::sin(i * 6.2831853 * 440 / 44100)); }, 44100));
    CHECK_NEAR(double(slow->frames()), 4 * 48000, 600);
    CHECK_NEAR(slow->data()[2 * 96000], std::sin(2 * 6.2831853 * 440), 0.02);
}

TEST(channels_are_chosen)
{
    CHECK(!channel_map({}).set);
    CHECK_EQ(channel_text(channel_map("0.0+0.1;1.3")), QString("0.0+0.1;1.3"));
    CHECK_EQ(channel_text(channel_map("0.0;")), QString("0.0;"));
    Mix m;
    /* Each of four channels has a level of its own. */
    const QString four = wav("four.wav", 4, [](int, int c) { return 0.1f * float(c + 1); }, 48000, 4);
    Clip *clip = m.put(0, four, 0, 50);
    const auto heard = [&](const char *map) {
        clip->settings["channels"] = map;
        const std::vector<float> out = m.get(9600, 100);
        return std::pair<double, double>{out[100], out[101]};
    };
    auto [a, b] = heard("0.2;0.3");
    CHECK_NEAR(a, 0.3, 1e-4);
    CHECK_NEAR(b, 0.4, 1e-4);
    std::tie(a, b) = heard("0.0+0.3;0.1");
    CHECK_NEAR(a, 0.25, 1e-4);
    CHECK_NEAR(b, 0.2, 1e-4);
    std::tie(a, b) = heard(";0.1");
    CHECK_EQ(a, 0);
    std::tie(a, b) = heard("1.0;0.9");
    CHECK_EQ(a, 0);
    CHECK_EQ(b, 0);
    /* The media's choice, until the clip has its own. */
    clip->settings.remove("channels");
    m.project.item(four)->settings["channels"] = "0.3;0.3";
    CHECK_NEAR(m.get(9600, 10)[0], 0.4, 1e-4);
    /* Two channels are those kept for the file already: no second copy. */
    const QString two = ramp();
    const SoundPtr whole = m.cache->wait(two), pair = m.cache->wait(AudioCache::pairOf(two, 0, 1));
    CHECK(whole && pair);
    if (whole && pair)
        CHECK_NEAR(pair->data()[2001], whole->data()[2001], 1e-9);
    const int kept = int(QDir(g_folder->filePath("cache")).entryList({"*.fvsnd"}).size());
    m.cache->release();
    m.cache->wait(AudioCache::pairOf(two, 0, 0));
    CHECK_EQ(int(QDir(g_folder->filePath("cache")).entryList({"*.fvsnd"}).size()), kept);
    /* A sequence in a sequence has a left and a right. */
    clip->settings["channels"] = "0.0;0.1";
    MediaItem nest;
    nest.id = "nest";
    nest.kind = MediaKind::Sequence;
    nest.audio = true;
    nest.sequence = m.project.current;
    m.project.media.append(nest);
    std::vector<float> out(20);
    m.project.item("nest")->settings["channels"] = "0.1;0.0";
    m.mixer.mixMedia(m.project, "nest", 0.5, 10, out.data(), true);
    CHECK_NEAR(out[0], 0.2, 1e-4);
    CHECK_NEAR(out[1], 0.1, 1e-4);
    /* And so has each of its tracks: 0.1 and 0.2, with 0.3 and 0.4 under them. */
    m.put(1, four, 0, 50)->settings["channels"] = "0.2;0.3";
    const QString first = QString::number(m.a(0).id), second = QString::number(m.a(1).id);
    const auto nested = [&](const QString &map) {
        m.project.item("nest")->settings["channels"] = map;
        m.mixer.mixMedia(m.project, "nest", 0.5, 10, out.data(), true);
        return std::pair<double, double>{out[0], out[1]};
    };
    std::tie(a, b) = nested("0.0;0.1");
    CHECK_NEAR(a, 0.4, 1e-4);
    CHECK_NEAR(b, 0.6, 1e-4);
    std::tie(a, b) = nested(second + ".0;" + first + ".1");
    CHECK_NEAR(a, 0.3, 1e-4);
    CHECK_NEAR(b, 0.2, 1e-4);
    std::tie(a, b) = nested(QString("%1.0+%1.1+%2.0;").arg(second, first));
    CHECK_NEAR(a, 0.45, 1e-4);
    CHECK_EQ(b, 0);
    std::tie(a, b) = nested("999999.0;");
    CHECK_NEAR(a, 0.4, 1e-4);
    /* A camera with four channels, and one that does not have them all. */
    MediaItem cameras;
    cameras.id = "cameras";
    cameras.kind = MediaKind::Multicam;
    cameras.audio = true;
    cameras.angles = {{four, "One"}, {two, "Two"}};
    m.project.media.append(cameras);
    if (!m.project.item(two)) {
        MediaItem other;
        other.id = other.path = two;
        other.audio = true;
        other.duration = 10;
        m.project.media.append(other);
    }
    Clip *shot = m.put(2, "cameras", 0, 50);
    m.a(0).mute = m.a(1).mute = true;
    shot->settings = {{"audio_angle", "0"}, {"channels", "0.3;0.2"}};
    CHECK_NEAR(m.get(9600, 10)[0], 0.4, 1e-4);
    CHECK_NEAR(m.get(9600, 10)[1], 0.3, 1e-4);
    shot->settings["audio_angle"] = "1";
    const std::vector<float> has = m.get(9600, 10);
    shot->settings.remove("channels");
    CHECK_NEAR(has[0], m.get(9600, 10)[0], 1e-4);
    /* Any camera's, whichever is heard: each at its mean, and they add up. */
    const double l = has[0], r = has[1];
    CHECK(std::abs(l) > 0.01 && std::abs(r) > 0.01);
    const auto check = [&](const char *map, double left, double right) {
        shot->settings["channels"] = map;
        const std::vector<float> now = m.get(9600, 10);
        CHECK_NEAR(now[0], left, 1e-4);
        CHECK_NEAR(now[1], right, 1e-4);
    };
    check("1000.3;1000.2", 0.4, 0.3);
    check("1000.0+1000.1;2000.1", 0.15, r);
    check("1000.3+2000.0;1000.3", 0.4 + l, 0.4);
    check("9000.0;1000.0", 0, 0.1);
    /* The same with a timeline of its own, and as clips of its files. */
    open_multicam(m.project, "cameras");
    Sequence &main = *m.project.sequence(m.project.current);
    const qint64 id = main.tracks[3].clips[0].id;
    shot = main.clip(id);
    check("1000.3+2000.0;1000.3", 0.4 + l, 0.4);
    /* A camera's track taken away: the others keep what was chosen of them. */
    Project without = m.project;
    const MediaItem item = *std::as_const(without).item("cameras");
    without.sequence(item.sequence)->tracks.removeIf([&](const Track &t) { return t.id == item.angles[0].video || t.id == item.angles[0].audio; });
    update_multicams(without);
    CHECK_EQ(without.sequence(without.current)->clip(id)->settings.value("channels").section(';', 0, 0).section('+', 1), QString("1000.0"));
    m.mixer.mix(without, without.current, 9600, 10, out.data(), true);
    CHECK_NEAR(out[0], l, 1e-4);
    CHECK_NEAR(out[1], 0, 1e-4);
    flatten_multicams(m.project, main, {});
    CHECK_NEAR(m.get(9600, 10)[0], 0.4 + l, 1e-4);
    CHECK_NEAR(m.get(9600, 10)[1], 0.4, 1e-4);
    CHECK_EQ(m.cache->reading().left, 0);
}

TEST(a_plugin_is_given_every_block_once)
{
    /* In the place of a VST3 plugin: what it is given, and for which effect. */
    namespace media = flux::broadcaster::media;
    struct Listener final : media::Vst3Plugin {
        std::vector<std::uint32_t> blocks;
        void process(float *samples, std::uint32_t frames, const float *) override
        {
            blocks.push_back(frames);
            for (std::uint32_t i = 0; i < frames * 2; ++i)
                samples[i] *= 0.5f;
        }
        void useSidechain(bool) override {}
    };
    auto listener = std::make_shared<Listener>();
    std::vector<std::pair<std::string, std::uint64_t>> asked;
    media::vst3_set_finder([&](const std::string &owner, std::uint64_t effect, const std::string &, const std::string &,
                               const std::string &) -> std::shared_ptr<media::Vst3Plugin> {
        asked.emplace_back(owner, effect);
        return listener;
    });
    Mix m;
    const QString path = wav("plugin.wav", 2, [](int, int) { return 0.5f; });
    MediaItem item;
    item.id = QStringLiteral("plugged");
    item.path = path;
    item.audio = true;
    item.duration = 2;
    m.project.media.append(item);
    Clip clip;
    clip.id = 901;
    clip.media = item.id;
    clip.length = 50;
    Effect effect;
    effect.id = 77;
    effect.kind = QStringLiteral("vst3:00");
    effect.text[QStringLiteral("path")] = QStringLiteral("none.vst3");
    clip.effects.append(effect);
    Track track;
    track.id = 900;
    track.video = false;
    track.clips.append(clip);
    Sequence s;
    s.id = QStringLiteral("with a plugin");
    s.rate = Rate::of(25);
    s.tracks.append(track);
    m.project.sequences.append(s);
    std::vector<float> out(5000 * 2);
    {
        AudioMix mix(m.cache);
        mix.mix(m.project, s.id, 0, 5000, out.data(), true);
    }
    media::vst3_set_finder({});
    CHECK_EQ(int(asked.size()), 1);
    CHECK(!asked.empty() && asked[0].first == "clip 901" && asked[0].second == 77);
    std::uint32_t sum = 0;
    for (const std::uint32_t frames : listener->blocks) {
        CHECK(frames <= 1024);
        sum += frames;
    }
    CHECK_EQ(int(sum), 5000);
    CHECK_NEAR(out[0], 0.25, 1e-3);
    CHECK_NEAR(out[9999], 0.25, 1e-3);
}

TEST(a_sound_is_heard_while_it_is_read)
{
    Mix m;
    /* Long enough to be caught on the way. */
    const QString path = wav("long.wav", 900, [](int i, int c) { return float(i % 1000) / (c ? -2000.0f : 2000.0f); });
    SoundPtr early;
    while (!early)
        early = m.cache->get(path, true);
    CHECK(early->growing());
    float out[200];
    early->read(5000, 100, out);
    bool right = true;
    for (int i = 0; i < 100; ++i)
        right = right && std::abs(out[i * 2] - float((5000 + i) % 1000) / 2000.0f) < 1e-5 && std::abs(out[i * 2 + 1] + out[i * 2]) < 1e-5;
    CHECK(right);
    int low[2] = {}, high[2] = {};
    CHECK(early->range(0, 20, 1, low, high));
    CHECK(high[0] > 16000 && high[1] == 0 && low[1] < -16000);
    /* The same one has all of it when it is whole, from the folder it is in then. */
    const SoundPtr whole = m.cache->wait(path);
    CHECK(whole && !whole->growing());
    early->read(899 * 48000 + 500, 1, out);
    CHECK_NEAR(out[0], 0.25, 1e-5);
    CHECK(QDir(g_folder->filePath("cache")).entryList({"*.part*"}).isEmpty());
    const QString other = g_folder->filePath("other");
    m.cache->setFolder(other);
    CHECK(m.cache->wait(wav("else.wav", 1, [](int, int) { return 0.5f; })) != nullptr);
    CHECK_EQ(int(QDir(other).entryList({"*.fvsnd"}).size()), 1);
    early->read(0, 1, out);
    CHECK_NEAR(out[0], 0, 1e-5);
}

TEST(samples_are_where_they_belong)
{
    Mix m;
    m.put(0, ramp(), 25, 50, 2.0);
    /* Frame 25 is sample 48000; the media's second 2 is there. */
    std::vector<float> out = m.get(47990, 100);
    CHECK_EQ(out[9 * 2], 0);
    CHECK_NEAR(out[10 * 2], 0.2, 1e-6);
    CHECK_NEAR(out[99 * 2], (96000 + 89) / 480000.0, 1e-6);
    out = m.get(48000 * 3 - 5, 10);
    CHECK(out[4 * 2] > 0.3);
    CHECK_EQ(out[5 * 2], 0);
}

TEST(speed_and_backwards)
{
    Mix m;
    Clip *clip = m.put(0, ramp(), 0, 50, 1.0);
    clip->speed = 2;
    clip->settings["keep_pitch"] = "0";
    CHECK_NEAR(m.get(4800, 4)[0], (48000 + 9600) / 480000.0, 1e-5);
    m.q().clip(clip->id)->speed = 0.5;
    CHECK_NEAR(m.get(4801, 4)[0], (48000 + 2400.5) / 480000.0, 1e-6);
    m.q().clip(clip->id)->speed = 1;
    m.q().clip(clip->id)->reverse = true;
    CHECK_NEAR(m.get(4800, 4)[0], (48000 - 4800) / 480000.0, 1e-6);
}

TEST(pitch_is_kept)
{
    Mix m;
    const QString tone = wav("tone.wav", 10, [](int i, int) { return float(0.5 * std::sin(i * 6.2831853 * 500 / 48000)); });
    Clip *clip = m.put(0, tone, 0, 100);
    clip->speed = 1.5;
    int crossings = 0;
    float last = 0;
    for (int block = 0; block < 100; ++block)
        for (std::vector<float> out = m.get(block * 480, 480); const float v : out)
            crossings += (last < 0) != (v < 0), last = v;
    CHECK_NEAR(crossings / 2.0, 500, 15);
}

TEST(crossfades_volume_and_pan)
{
    Mix m;
    m.put(0, steady(), 0, 50);
    m.put(0, steady(), 50, 50, 3);
    CHECK(add_transition(m.project, m.q(), m.a(0).id, 50, "constant_gain", 20, 0, 1) != 0);
    m.a(0).transitions.clear();
    /* Out of one, into the other. */
    set_fade(m.project, m.q(), m.a(0).clips[0].id, Edge::End, 10, "constant_gain");
    set_fade(m.project, m.q(), m.a(0).clips[1].id, Edge::Start, 10, "constant_gain");
    CHECK_EQ(int(m.a(0).transitions.size()), 2);
    CHECK_NEAR(m.get(48000 * 2 - 9600, 2)[0], 0.25, 1e-3);
    CHECK_NEAR(m.get(48000 * 2 - 1, 2)[0], 0, 1e-3);
    CHECK_NEAR(m.get(48000 * 2, 2)[0], 0, 1e-3);
    CHECK_NEAR(m.get(48000 * 2 + 9600, 2)[0], 0.25, 1e-3);
    set_fade(m.project, m.q(), m.a(0).clips[1].id, Edge::Start, 10, {}, 50.0);
    CHECK_NEAR(m.get(48000 * 2 + 9600, 2)[0], 0.5 * std::sqrt(0.5), 1e-3);
    m.a(0).transitions.clear();
    add_transition(m.project, m.q(), m.a(0).id, 50, "constant_gain", 20, 0, 1);
    /* The two halves of the same sound add up to it. */
    for (const std::int64_t at : {48000 * 2 - 19000, 48000 * 2 - 100, 48000 * 2, 48000 * 2 + 15000})
        CHECK_NEAR(m.get(at, 2)[0], 0.5, 1e-4);
    m.a(0).transitions.clear();
    Clip *clip = &m.a(0).clips[0];
    clip->params["volume"].addKey(0, 0, Ease::Linear);
    clip->params["volume"].addKey(1, -20, Ease::Linear);
    CHECK_NEAR(m.get(24000, 200)[0], 0.5 * std::pow(10, -0.5), 1e-3);
    clip->params["volume"] = Param(-60);
    CHECK_EQ(m.get(24000, 2)[0], 0);
    clip->params.clear();
    m.a(0).pan = 100;
    CHECK_NEAR(m.get(100, 2)[0], 0, 1e-6);
    CHECK_NEAR(m.get(100, 2)[1], 0.5, 1e-6);
    m.a(0).pan = 0;
    m.a(0).volume = -6.0206;
    CHECK_NEAR(m.get(100, 2)[0], 0.25, 1e-4);
    CHECK_NEAR(m.mixer.peaks().at(m.a(0).id).left, 0.25, 1e-4);
    m.q().volume = -6.0206;
    CHECK_NEAR(m.get(100, 2)[0], 0.125, 1e-4);
}

TEST(mute_solo_and_effects)
{
    Mix m;
    m.put(0, steady(), 0, 50);
    m.put(1, steady(), 0, 50);
    CHECK_NEAR(m.get(100, 2)[0], 1.0, 1e-5);
    m.a(1).mute = true;
    CHECK_NEAR(m.get(100, 2)[0], 0.5, 1e-5);
    m.a(1).mute = false;
    m.a(1).solo = true;
    m.a(0).volume = 10;
    CHECK_NEAR(m.get(100, 2)[0], 0.5, 1e-5);
    m.a(1).effects.append({m.project.newId(), "gain", true, {{"db", Param(-6.0206)}}, {}});
    CHECK_NEAR(m.get(100, 64)[60], 0.25, 1e-3);
    m.a(1).effects[0].enabled = false;
    CHECK_NEAR(m.get(100, 64)[60], 0.5, 1e-3);
}

/* What is heard does not depend on how it is asked for. */
TEST(blocks_join_without_a_seam)
{
    Mix m;
    const QString tone = wav("two.wav", 10, [](int i, int c) { return float(0.4 * std::sin(i * (c ? 0.05 : 0.031))); });
    Clip *clip = m.put(0, tone, 3, 60, 0.5);
    clip->params["volume"].addKey(0.5, 0, Ease::Linear);
    clip->params["volume"].addKey(2, -12, Ease::Linear);
    m.a(0).effects.append({m.project.newId(), "eq3", true, {{"low", Param(6)}, {"high", Param(-6)}}, {}});
    const std::vector<float> whole = m.get(0, 48000);
    m.mixer.reset();
    std::vector<float> pieces;
    for (int at = 0; at < 48000; at += 480) {
        const std::vector<float> piece = m.get(at, 480);
        pieces.insert(pieces.end(), piece.begin(), piece.end());
    }
    double worst = 0;
    for (std::size_t i = 0; i < whole.size(); ++i)
        worst = std::max(worst, double(std::abs(whole[i] - pieces[i])));
    CHECK(worst < 2e-3);
}

TEST(nested_sound)
{
    Mix m;
    Sequence inner = make_sequence(m.project, "Inner", 320, 180, {50, 1}, 1, 1);
    m.project.sequences.append(inner);
    m.put(0, ramp(), 0, 1);
    Sequence *q = m.project.sequence(inner.id);
    Clip clip;
    clip.media = ramp();
    clip.start = 50;
    clip.length = 100;
    place(m.project, *q, {{q->tracks[1].id, clip}}, false);
    MediaItem item;
    item.id = "nest";
    item.kind = MediaKind::Sequence;
    item.sequence = inner.id;
    m.project.media.append(item);
    m.a(0).clips.clear();
    m.put(1, "nest", 25, 100);
    CHECK_NEAR(m.get(48000 * 2 + 4800, 2)[0], 4800 / 480000.0, 1e-6);
    CHECK_EQ(m.get(48000 + 100, 2)[0], 0);
}

/* ---- listening ---- */

namespace {

/* The same noise each time: a voice of bursts. */
float hash(int n)
{
    std::uint64_t x = std::uint64_t(std::uint32_t(n)) * 0x9E3779B97F4A7C15ull + 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return float(std::uint32_t((x ^ (x >> 31)) >> 32)) / 2147483648.0f - 1.0f;
}
/* Syllables: noise that comes and goes, none as long as the one before. */
float voice(int i)
{
    static const std::vector<float> made = [] {
        std::vector<float> out;
        for (int n = 0; out.size() < 48000 * 200; ++n) {
            const int length = 6500 + int(3500 * hash(n * 5 + 1));
            const float loud = hash(n * 3 + 1) > -0.7f ? 0.4f + 0.25f * hash(n * 7) : 0;
            for (int k = 0; k < length; ++k)
                out.push_back(loud * hash(int(out.size()) / 3) * float(1 - double(k) / length));
        }
        return out;
    }();
    return made[std::size_t(i) % made.size()];
}

} // namespace

TEST(recordings_line_up)
{
    Mix m;
    const SoundPtr a = m.cache->wait(wav("cam-a.wav", 40, [](int i, int) { return voice(i) + 0.01f * hash(i); }));
    /* Another microphone: later, quieter, upside down, noisier. */
    constexpr int kLate = 12 * 48000 + 1234;
    const SoundPtr b = m.cache->wait(
        wav("cam-b.wav", 20, [](int i, int) { return -0.3f * voice(i + kLate) + 0.02f * hash(i + 777777); }));
    Alignment found = align(*a, *b);
    std::printf("  %.5f s, sure %.2f\n", found.offset, found.confidence);
    CHECK_NEAR(found.offset, kLate / 48000.0, 0.001);
    CHECK(found.confidence > kSure);
    found = align(*b, *a);
    CHECK_NEAR(found.offset, -kLate / 48000.0, 0.001);
    /* Nothing in common. */
    const SoundPtr c =
        m.cache->wait(wav("other.wav", 20, [](int i, int) { return voice(i + 120 * 48000) + 0.01f * hash(i + 5); }));
    found = align(*a, *c);
    std::printf("  unrelated: sure %.2f\n", found.confidence);
    CHECK(found.confidence < kSure);
    /* Far away in a noisy room. */
    const SoundPtr d = m.cache->wait(
        wav("far.wav", 20, [](int i, int) { return 0.1f * voice(i + 48000 * 7) + 0.05f * voice(i + 48000 * 7 - 900) + 0.05f * hash(i + 500000000); }));
    found = align(*a, *d);
    std::printf("  far away: %.4f s, sure %.2f\n", found.offset, found.confidence);
    CHECK_NEAR(found.offset, 7, 0.02);
    CHECK(found.confidence > kSure);
}

TEST(speakers_are_told_apart)
{
    Mix m;
    /* One speaks 0-4 and 10-14, the other 5-9 and 13-18; each is heard in
     * the other's microphone. */
    const auto one = [](int i) { return i < 4 * 48000 || (i >= 10 * 48000 && i < 14 * 48000) ? voice(i) : 0.0f; };
    const auto two = [](int i) {
        return (i >= 5 * 48000 && i < 9 * 48000) || (i >= 13 * 48000 && i < 18 * 48000) ? voice(i + 5000000) : 0.0f;
    };
    const SoundPtr a = m.cache->wait(wav("mic-a.wav", 20, [&](int i, int) { return one(i) + 0.15f * two(i) + 0.002f * hash(i); }));
    const SoundPtr b = m.cache->wait(wav("mic-b.wav", 20, [&](int i, int) { return 0.4f * two(i) + 0.06f * one(i) + 0.002f * hash(i + 9); }));
    const auto talk = speaking({levels(*a, 0, 20), levels(*b, 0, 20)});
    const auto at = [&](int who, double t) { return bool(talk[std::size_t(who)][std::size_t(t / kLevelStep)]); };
    CHECK(at(0, 2) && !at(1, 2));
    CHECK(!at(0, 7) && at(1, 7));
    CHECK(at(0, 11.5) && !at(1, 11.5));
    CHECK(!at(0, 16) && at(1, 16));
    CHECK(!at(0, 19) && !at(1, 19));
    /* Shown by whoever talks. */
    CameraPlan plan;
    plan.angles = 3;
    plan.shows = {{1}, {2}};
    plan.wide = {0};
    plan.shortest = 1.5;
    plan.longest = 30;
    const std::vector<Pick> picks = plan_cameras(plan, 20, talk, {}, {});
    for (const Pick &p : picks)
        std::printf("  %.2f: %d\n", p.start, p.angle);
    const auto shown = [&](double t) {
        int angle = -1;
        for (const Pick &p : picks)
            if (p.start <= t)
                angle = p.angle;
        return angle;
    };
    CHECK_EQ(shown(2), 1);
    CHECK_EQ(shown(7), 2);
    CHECK_EQ(shown(12), 1);
    CHECK_EQ(shown(16.5), 2);
    const auto silent = quiet(levels(*a, 0, 20), 0.6, 0.1);
    CHECK(!silent.empty());
}

TEST(plans_keep_their_rules)
{
    Beats beat;
    beat.tempo = 120;
    for (int i = 0; i < 400; ++i) {
        beat.times.push_back(0.25 + i * 0.5);
        beat.strength.push_back(i % 100 < 50 ? 0.95f : 0.4f);
    }
    std::vector<std::vector<bool>> talk(2, std::vector<bool>(4000));
    for (std::size_t i = 0; i < 4000; ++i)
        talk[(i / 400) % 2][i] = true;
    for (std::uint32_t seed = 1; seed < 60; ++seed)
        for (const CameraPlan::By by : {CameraPlan::By::Speaker, CameraPlan::By::Music, CameraPlan::By::Pace}) {
            CameraPlan plan;
            plan.by = by;
            plan.angles = 4;
            plan.shows = {{1}, {2, 3}};
            plan.wide = {0};
            plan.seed = seed;
            const std::vector<Pick> picks = plan_cameras(plan, 200, talk, std::vector<float>(4000, -20.0f), beat);
            CHECK(!picks.empty() && picks.front().start == 0);
            for (std::size_t i = 1; i < picks.size(); ++i) {
                CHECK(picks[i].angle != picks[i - 1].angle);
                CHECK(picks[i].angle >= 0 && picks[i].angle < 4);
                CHECK(picks[i].start - picks[i - 1].start > plan.shortest - 0.01);
                CHECK(picks[i].start - picks[i - 1].start < plan.longest + 6);
                if (by == CameraPlan::By::Music)
                    CHECK_NEAR(std::fmod(picks[i].start - 0.25, 0.5), 0, 1e-6);
            }
            CHECK(picks.size() > 10);
        }
}

TEST(cameras_that_move_are_left_alone)
{
    Beats beat;
    beat.tempo = 120;
    for (int i = 0; i < 400; ++i) {
        beat.times.push_back(0.25 + i * 0.5);
        beat.strength.push_back(0.7f);
    }
    std::vector<std::vector<bool>> talk(2, std::vector<bool>(4000));
    for (std::size_t i = 0; i < 4000; ++i)
        talk[(i / 400) % 2][i] = true;
    /* One camera out of four moves at any time, in turns of ten seconds. */
    std::vector<std::vector<bool>> moving(4, std::vector<bool>(400));
    for (std::size_t i = 0; i < 400; ++i)
        moving[(i / 20) % 4][i] = true;
    int away = 0, close = 0, wide = 0, all = 0;
    for (std::uint32_t seed = 1; seed < 60; ++seed)
        for (const CameraPlan::By by : {CameraPlan::By::Speaker, CameraPlan::By::Music, CameraPlan::By::Pace, CameraPlan::By::Still}) {
            CameraPlan plan;
            plan.by = by;
            plan.angles = 4;
            plan.shows = {{1}, {2, 3}};
            plan.wide = {0};
            plan.close = {1, 2};
            plan.seed = seed;
            plan.moving = moving;
            const std::vector<Pick> picks = plan_cameras(plan, 200, talk, std::vector<float>(4000, -20.0f), beat);
            CHECK(picks.size() > 8);
            for (std::size_t i = 1; i < picks.size(); ++i) {
                CHECK(!moving[std::size_t(picks[i].angle)][std::size_t(picks[i].start / kLookStep)]);
                CHECK(picks[i].start - picks[i - 1].start > plan.shortest - 0.01);
                /* Nor does one that began to move stay. */
                if (by == CameraPlan::By::Still)
                    for (double t = picks[i - 1].start + plan.shortest + kLookStep; t < picks[i].start; t += kLookStep)
                        away += moving[std::size_t(picks[i - 1].angle)][std::size_t(t / kLookStep)];
            }
            /* Every camera moves: nothing to cut to, and no end to wait for. */
            plan.moving.assign(4, std::vector<bool>(400, true));
            CHECK_EQ(int(plan_cameras(plan, 200, talk, {}, beat).size()), 1);
            /* More of what was asked for. */
            plan.moving.clear();
            if (by == CameraPlan::By::Pace)
                for (const int favour : {1, -1}) {
                    plan.favour = favour;
                    for (const Pick &p : plan_cameras(plan, 200, talk, {}, beat)) {
                        close += favour > 0 && p.angle != 3 && p.angle != 0;
                        wide += favour < 0 && p.angle == 0;
                        all += favour > 0;
                    }
                }
        }
    std::printf("  %d of %d close, %d wide, %d too late\n", close, all, wide, away);
    CHECK_EQ(away, 0);
    CHECK(close > all * 0.6);
    CHECK(wide > all * 0.33);
}

/* Of two cameras the next is always the other one: what there is more of has
 * to stay for longer. */
TEST(two_cameras_share_the_time_as_asked)
{
    Beats beat;
    beat.tempo = 120;
    for (int i = 0; i < 2000; ++i) {
        beat.times.push_back(0.25 + i * 0.5);
        beat.strength.push_back(0.7f);
    }
    for (const CameraPlan::By by : {CameraPlan::By::Still, CameraPlan::By::Pace, CameraPlan::By::Music})
        for (const bool named : {true, false}) { /* both sizes said, or only the one asked for */
            double share[3] = {};
            for (const int favour : {-1, 0, 1}) {
                for (std::uint32_t seed = 1; seed <= 20; ++seed) {
                    CameraPlan plan;
                    plan.by = by;
                    plan.angles = 2;
                    if (named || favour >= 0)
                        plan.close = {0};
                    if (named || favour < 0)
                        plan.wide = {1};
                    plan.favour = favour;
                    plan.seed = seed;
                    const std::vector<Pick> picks = plan_cameras(plan, 1000, {}, {}, beat);
                    for (std::size_t i = 0; i < picks.size(); ++i) {
                        const double lasts = (i + 1 < picks.size() ? picks[i + 1].start : 1000) - picks[i].start;
                        share[favour + 1] += picks[i].angle == 0 ? lasts / 20000 : 0;
                        if (i + 1 < picks.size())
                            CHECK(lasts > plan.shortest - 0.01 && lasts < plan.longest + 0.01);
                    }
                }
            }
            std::printf("  the close one is on for %.2f, %.2f, %.2f of the time\n", share[0], share[1], share[2]);
            CHECK(share[0] < 0.32);
            CHECK(share[1] > 0.4 && share[1] < 0.6);
            CHECK(share[2] > 0.68);
        }
}

TEST(always_close_unless_it_moves)
{
    CameraPlan plan;
    plan.by = CameraPlan::By::Still;
    plan.angles = 2;
    plan.close = {1};
    plan.wide = {0};
    plan.onlyClose = true;
    CHECK(plan_cameras(plan, 200, {}, {}, {}) == (std::vector<Pick>{{0, 1}}));
    /* The close one moves from 50 to 60 and, for a moment, at 100; the other
     * from 54 to 56, when there is nothing better. */
    plan.moving.assign(2, std::vector<bool>(400));
    for (int i = 100; i < 120; ++i)
        plan.moving[1][std::size_t(i)] = true;
    plan.moving[1][200] = true;
    for (int i = 108; i < 112; ++i)
        plan.moving[0][std::size_t(i)] = true;
    const std::vector<Pick> picks = plan_cameras(plan, 200, {}, {}, {});
    for (const Pick &p : picks)
        std::printf("  %.2f: %d\n", p.start, p.angle);
    CHECK_EQ(int(picks.size()), 5);
    CHECK(picks[1].angle == 0 && picks[1].start == 50);
    CHECK(picks[2].angle == 1 && picks[2].start >= 60 && picks[2].start < 61);
    CHECK(picks[3].angle == 0 && picks[3].start == 100);
    CHECK(picks[4].angle == 1 && picks[4].start < 103);
    /* It moves as it begins. */
    plan.moving[1][0] = true;
    CHECK_EQ(plan_cameras(plan, 200, {}, {}, {}).front().angle, 0);
    /* All of them, always: the close one. */
    plan.moving.assign(2, std::vector<bool>(400, true));
    CHECK(plan_cameras(plan, 200, {}, {}, {}) == (std::vector<Pick>{{0, 1}}));
    /* Two close ones change between them, and the wide one is not needed. */
    plan.moving.clear();
    plan.angles = 3;
    plan.close = {1, 2};
    const std::vector<Pick> two = plan_cameras(plan, 200, {}, {}, {});
    CHECK(two.size() > 10);
    CHECK(std::none_of(two.begin(), two.end(), [](const Pick &p) { return p.angle == 0; }));
}

TEST(beats_of_music)
{
    Mix m;
    /* 126 in a minute: a drum, with a cymbal between and a melody over it. */
    constexpr double kBeat = 60.0 / 126 * 48000;
    const SoundPtr music = m.cache->wait(wav("music.wav", 30, [](int i, int) {
        const double p = std::fmod(i + 0.0, kBeat), q = std::fmod(i + kBeat / 2, kBeat);
        return float(0.7 * std::exp(-p / 2500) * std::sin(p * 0.008) + 0.12 * std::exp(-q / 700) * hash(i) +
                     0.08 * std::sin(i * 0.03 * (1 + (i / 90000) % 4)));
    }));
    const Beats found = beats(*music, 0, 30);
    std::printf("  %.2f in a minute, %d beats\n", found.tempo, int(found.times.size()));
    CHECK_NEAR(found.tempo, 126, 0.7);
    CHECK(found.times.size() > 55 && found.times.size() < 68);
    double worst = 0;
    for (std::size_t i = 3; i + 3 < found.times.size(); ++i) {
        const double off = std::fmod(found.times[i] * 48000 / kBeat + 0.5, 1.0) - 0.5;
        worst = std::max(worst, std::abs(off) * kBeat / 48000);
    }
    std::printf("  at most %.0f ms off\n", worst * 1000);
    CHECK(worst < 0.03);
    CHECK(beats(*m.cache->wait(wav("nothing.wav", 10, [](int, int) { return 0.0f; })), 0, 10).times.empty());
}

TEST(cuts_of_a_multicam_clip)
{
    Mix m;
    MediaItem item;
    item.id = "cams";
    item.kind = MediaKind::Multicam;
    item.duration = 0;
    item.angles = {{"a", "1", 0}, {"b", "2", 0}, {"c", "3", 0}};
    m.project.media.append(item);
    Clip clip;
    clip.media = "cams";
    clip.start = 50;
    clip.length = 500;
    const qint64 id = *place(m.project, m.q(), {{m.q().tracks[0].id, clip}}, false).begin();
    CHECK_EQ(apply_cameras(m.project, m.q(), id, {{0, 1}, {4, 2}, {10, 0}, {30, 1}}).size(), 3);
    const Track &row = m.q().tracks[0];
    CHECK_EQ(row.clips.size(), 3);
    CHECK_EQ(row.clips.value(0).angle, 1);
    CHECK_EQ(row.clips.value(1).start, 150);
    CHECK_EQ(row.clips.value(1).angle, 2);
    CHECK_EQ(row.clips.value(2).angle, 0);
    CHECK_NEAR(row.clips.value(2).in, 10, 1e-9);
}

TEST(a_montage_uses_everything_once)
{
    Beats beat;
    beat.tempo = 100;
    for (int i = 0; i < 100; ++i) {
        beat.times.push_back(i * 0.6);
        beat.strength.push_back(0.7f);
    }
    std::vector<Source> sources;
    for (int i = 0; i < 6; ++i)
        sources.push_back({QString::number(i), 20.0 + i, std::vector<float>(40, 0.5f), false});
    std::fill(sources[2].look.begin() + 20, sources[2].look.begin() + 30, 1.0f);
    const auto shots = plan_montage(sources, beat, 30, 0.5, 3);
    double total = 0;
    QStringList seen;
    for (const MontageShot &shot : shots) {
        total += shot.length;
        if (!seen.contains(shot.media))
            seen.append(shot.media);
        CHECK(shot.in >= 0 && shot.in + shot.length <= 26);
    }
    CHECK_NEAR(total, 30, 1e-6);
    CHECK_EQ(seen.size(), 6);
    CHECK(shots.size() > 2 && shots[2].in >= 9.5 && shots[2].in + shots[2].length <= 15.6);
}

/* The sound of a camera is its track in the multicam's timeline. */
TEST(multicam_timeline_sound)
{
    Mix m;
    m.put(0, ramp(), 0, 10);
    m.put(0, steady(), 10, 10);
    m.a(0).clips.clear();
    MediaItem item;
    item.id = "multi";
    item.kind = MediaKind::Multicam;
    item.audio = true;
    item.fps = 25;
    /* An offset between two frames. */
    item.angles = {{steady(), "One", 0}, {ramp(), "Two", 1.01}};
    m.project.media.append(item);
    Clip clip;
    clip.media = "multi";
    clip.length = 200;
    clip.settings["audio_angle"] = "1";
    place(m.project, m.q(), {{m.a(0).id, clip}}, false);
    const std::vector<float> was = m.get(96000, 480);
    CHECK_NEAR(was[0], (96000 - 48480) / 480000.0, 1e-6);
    const QString id = open_multicam(m.project, "multi");
    const auto same = [](const std::vector<float> &a, const std::vector<float> &b) {
        for (std::size_t i = 0; i < a.size(); ++i)
            if (std::abs(a[i] - b[i]) > 1e-6)
                return false;
        return true;
    };
    CHECK(same(was, m.get(96000, 480)));
    /* Muted and with another track solo there, it is heard here. */
    Sequence &own = *m.project.sequence(id);
    Track *two = own.track(m.project.item("multi")->angles[1].audio);
    two->mute = true;
    own.track(m.project.item("multi")->angles[0].audio)->solo = true;
    CHECK(same(was, m.get(96000, 480)));
    /* Its track's level and its place in time count. */
    two->volume = -6.0206;
    CHECK_NEAR(m.get(96000, 480)[0], was[0] / 2, 1e-5);
    two->volume = 0;
    two->clips[0].start += 5;
    CHECK_NEAR(m.get(96000, 480)[0], was[0] - 9600 / 480000.0, 1e-6);
}

TEST(cache_limit)
{
    const QString folder = g_folder->filePath("limited");
    QStringList sources;
    for (int n = 0; n < 4; ++n)
        sources << wav(qPrintable(QStringLiteral("limit%1.wav").arg(n)), 10, [n](int, int) { return 0.1f * float(n + 1); });
    const auto age = [&](const QString &file, int hours) {
        QFile f(file);
        CHECK(f.open(QIODevice::ReadWrite));
        CHECK(f.setFileTime(QDateTime::currentDateTime().addSecs(-3600 * hours), QFileDevice::FileModificationTime));
    };
    const auto kept = [&] { return QDir(folder).entryList({"*.fvsnd"}, QDir::Files); };
    AudioCache cache(folder);
    QStringList names; /* in the order they were made */
    for (int n = 0; n < 3; ++n) {
        CHECK(cache.wait(sources[n]) != nullptr);
        for (const QString &name : kept())
            if (!names.contains(name))
                names << name;
    }
    CHECK_EQ(int(names.size()), 3);
    const qint64 one = cache.size() / 3;
    CHECK(one > 10 * 48000 * 8);

    /* In use: they stay, whatever the limit, and can still be read. */
    cache.setLimit(one);
    CHECK_EQ(int(kept().size()), 3);
    float out[2];
    cache.wait(sources[0])->read(1000, 1, out);
    CHECK_NEAR(out[0], 0.1, 1e-3);

    /* Another project: the one used longest ago goes, and only it. */
    cache.release();
    age(folder + "/" + names[0], 3);
    age(folder + "/" + names[1], 2);
    age(folder + "/" + names[2], 1);
    cache.setLimit(one * 2 + 100);
    CHECK(!kept().contains(names[0]) && kept().size() == 2);
    /* Used again, it is not the oldest any more; a new one pushes the other out. */
    CHECK(cache.wait(sources[1]) != nullptr);
    CHECK(QFileInfo(folder + "/" + names[1]).lastModified().secsTo(QDateTime::currentDateTime()) < 60);
    cache.release();
    CHECK(cache.wait(sources[3]) != nullptr);
    CHECK(kept().contains(names[1]) && !kept().contains(names[2]) && kept().size() == 2);
    /* One that went is made again. */
    CHECK(cache.wait(sources[0]) != nullptr);

    /* Only its own files, also in a folder it leaves. */
    cache.release();
    for (const char *name : {"holiday.wav", "mine.fvsnd", "title-song.wav"}) {
        QFile other(folder + "/" + name);
        CHECK(other.open(QIODevice::WriteOnly) && other.write("x") == 1);
    }
    cache.setLimit(0);
    cache.clear();
    CHECK_EQ(cache.size(), qint64(0));
    CHECK(cache.wait(sources[2]) != nullptr);
    cache.release();
    AudioCache::empty(folder);
    CHECK_EQ(int(QDir(folder).entryList(QDir::Files).size()), 3);
}

TEST(loudness_as_broadcasters_count)
{
    /* EBU Tech 3341: a 1 kHz sine at -23 dBFS on both sides is -23 LUFS. */
    const auto sine = [](double db, double seconds) {
        std::vector<float> out(std::size_t(seconds * kSampleRate) * 2);
        for (std::size_t i = 0; i < out.size() / 2; ++i)
            out[i * 2] = out[i * 2 + 1] = float(std::pow(10, db / 20) * std::sin(2 * 3.14159265358979 * 1000 * double(i) / kSampleRate));
        return out;
    };
    std::vector<float> tone = sine(-23, 10);
    CHECK_NEAR(loudness_of(tone.data(), tone.size() / 2), -23.0, 0.1);
    CHECK_NEAR(peak_of(tone.data(), tone.size() / 2), -23.0, 0.05);
    /* Silence after it does not count. */
    tone.resize(tone.size() * 2);
    CHECK_NEAR(loudness_of(tone.data(), tone.size() / 2), -23.0, 0.2);
    CHECK(loudness_of(std::vector<float>(96000).data(), 48000) < -70);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir folder;
    g_folder = &folder;
    return run_tests(argc, argv);
}
