#include "look.h"

#include "ffmpeg.h"
#include "frame-reader.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QMutex>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

#include <windows.h>

namespace flux::vision {

namespace {

constexpr int kW = 64, kH = 36;
using Small = std::array<float, kW * kH>;

/* The brightness of the picture, w by h, 0..1: each is the mean of `each` by
 * `each` points. */
void shrink(const VideoFrame &f, int w, int h, int each, float *out)
{
    const auto luma = [&](std::uint32_t x, std::uint32_t y) -> float {
        const std::size_t at = std::size_t(y) * f.width + x;
        switch (f.format) {
        case DXGI_FORMAT_NV12: return f.data[at] / 255.0f;
        case DXGI_FORMAT_P010: return f.data[at * 2 + 1] / 255.0f;
        case DXGI_FORMAT_R16G16B16A16_UNORM: return f.data[at * 8 + 3] / 255.0f;
        default: return f.data[at * 4 + 1] / 255.0f;
        }
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float sum = 0;
            for (int j = 0; j < each; ++j)
                for (int i = 0; i < each; ++i)
                    sum += luma(std::min(f.width - 1, std::uint32_t((x + (i + 0.5) / each) * f.width / w)),
                                std::min(f.height - 1, std::uint32_t((y + (j + 0.5) / each) * f.height / h)));
            out[y * w + x] = sum / float(each * each);
        }
}

Small small_of(const VideoFrame &f)
{
    Small out{};
    shrink(f, kW, kH, 3, out.data());
    return out;
}

/* Blocks of a picture looked for around their place in the one before. */
constexpr int kMoveW = 160, kMoveH = 90, kBlock = 16, kReach = 6;
using Sheet = std::vector<float>;

/* How much of what there is to see is where it was, 0..1. A camera that stands
 * leaves the room behind the people in its place; one that moves, hardly
 * anything. */
double in_place(const Sheet &was, const Sheet &is)
{
    constexpr int kAcross = (kMoveW - 2 * kReach) / kBlock, kDown = (kMoveH - 2 * kReach) / kBlock;
    constexpr int kLeft = (kMoveW - kAcross * kBlock) / 2, kTop = (kMoveH - kDown * kBlock) / 2;
    struct Block {
        double detail = 0; /* in its poorer direction: a lone edge hides what goes along it */
        bool same = false;
    };
    std::vector<Block> blocks;
    for (int by = 0; by < kDown; ++by)
        for (int bx = 0; bx < kAcross; ++bx) {
            const int x0 = kLeft + bx * kBlock, y0 = kTop + by * kBlock;
            double xx = 0, yy = 0, xy = 0;
            for (int y = y0; y < y0 + kBlock; ++y)
                for (int x = x0; x < x0 + kBlock; ++x) {
                    const std::size_t p = std::size_t(y * kMoveW + x);
                    const double gx = is[p + 1] - is[p - 1], gy = is[p + kMoveW] - is[p - kMoveW];
                    xx += gx * gx, yy += gy * gy, xy += gx * gy;
                }
            Block block;
            block.detail = ((xx + yy) / 2 - std::sqrt((xx - yy) * (xx - yy) / 4 + xy * xy)) / (kBlock * kBlock);
            const auto off = [&](int dx, int dy) {
                double sum = 0;
                for (int y = y0; y < y0 + kBlock; ++y)
                    for (int x = x0; x < x0 + kBlock; ++x) {
                        const double d = double(is[std::size_t(y * kMoveW + x)]) - was[std::size_t((y + dy) * kMoveW + x + dx)];
                        sum += d * d;
                    }
                return sum / (kBlock * kBlock);
            };
            const double still = off(0, 0);
            double best = still;
            int mx = 0, my = 0;
            if (still > 2e-6)
                for (int dy = -kReach; dy <= kReach; ++dy)
                    for (int dx = -kReach; dx <= kReach; ++dx)
                        if (const double d = off(dx, dy); d < best)
                            best = d, mx = dx, my = dy;
            bool moved = false;
            if (mx || my) {
                moved = best < still * 0.8;
            } else if (still > 2e-6) {
                /* Less than one point: from how it gets worse to each side. */
                const auto part = [&](double before, double after) {
                    const double bend = before + after - 2 * still;
                    return bend > 1e-9 ? 0.5 * (before - after) / bend : 0.0;
                };
                moved = std::hypot(part(off(-1, 0), off(1, 0)), part(off(0, -1), off(0, 1))) > 0.2;
            }
            /* Less off than one point to a side would make it. */
            block.same = !moved && (still <= 2e-6 || still < (xx + yy) / 8 / (kBlock * kBlock));
            blocks.push_back(block);
        }
    /* Those with detail say it; with few of them, the best there are. */
    std::sort(blocks.begin(), blocks.end(), [](const Block &a, const Block &b) { return a.detail > b.detail; });
    std::size_t count = 0;
    while (count < blocks.size() && blocks[count].detail > 1e-4)
        ++count;
    count = std::max<std::size_t>(count, 6);
    double same = 0, all = 0;
    for (std::size_t i = 0; i < count; ++i)
        if (blocks[i].detail > 1e-6)
            all += 1, same += blocks[i].same;
    return all < 3 ? 1 : same / all;
}

/* The key pictures of a file, each read and decoded by itself. */
class KeyPictures {
public:
    bool open(const QString &path)
    {
        m_format = open_input(path, nullptr);
        if (!m_format)
            return false;
        const AVCodec *decoder = nullptr;
        m_stream = av_find_best_stream(m_format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (m_stream < 0 || !decoder)
            return false;
        for (unsigned i = 0; i < m_format->nb_streams; ++i)
            m_format->streams[i]->discard = int(i) == m_stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
        const AVStream *s = m_format->streams[m_stream];
        m_codec.reset(avcodec_alloc_context3(decoder));
        avcodec_parameters_to_context(m_codec.get(), s->codecpar);
        m_codec->pkt_timebase = s->time_base;
        m_codec->thread_count = 1;
        m_codec->skip_loop_filter = AVDISCARD_ALL;
        if (avcodec_open2(m_codec.get(), decoder, nullptr) < 0)
            return false;
        const double zero = m_format->start_time != AV_NOPTS_VALUE ? double(m_format->start_time) / AV_TIME_BASE : 0;
        for (int i = 0; i < avformat_index_get_entries_count(s); ++i)
            if (const AVIndexEntry *e = avformat_index_get_entry(m_format->streams[m_stream], i); e && (e->flags & AVINDEX_KEYFRAME)) {
                m_at.push_back(e->timestamp);
                m_times.push_back(double(e->timestamp) * av_q2d(s->time_base) - zero);
            }
        return std::is_sorted(m_times.begin(), m_times.end());
    }
    /* When each is, about: the index has when they are decoded. */
    const std::vector<double> &times() const { return m_times; }
    /* The one nearest to a time, no further from it than that; or -1. */
    int nearest(double time, double most) const
    {
        const auto after = std::lower_bound(m_times.begin(), m_times.end(), time);
        int best = -1;
        for (const auto it : {after, after == m_times.begin() ? after : after - 1})
            if (it != m_times.end() && std::abs(*it - time) <= most) {
                most = std::abs(*it - time);
                best = int(it - m_times.begin());
            }
        return best;
    }

    bool picture(int which, Sheet &out)
    {
        if (which < 0 || av_seek_frame(m_format.get(), m_stream, m_at[std::size_t(which)], AVSEEK_FLAG_BACKWARD) < 0)
            return false;
        avcodec_flush_buffers(m_codec.get());
        bool sent = false;
        for (int i = 0; i < 100 && !sent && av_read_frame(m_format.get(), m_packet.get()) >= 0; ++i) {
            if (m_packet->stream_index == m_stream && (m_packet->flags & AV_PKT_FLAG_KEY))
                sent = avcodec_send_packet(m_codec.get(), m_packet.get()) >= 0;
            av_packet_unref(m_packet.get());
        }
        if (!sent)
            return false;
        avcodec_send_packet(m_codec.get(), nullptr);
        if (avcodec_receive_frame(m_codec.get(), m_frame.get()) < 0)
            return false;
        const bool good = grey(*m_frame, out);
        av_frame_unref(m_frame.get());
        return good;
    }

private:
    /* As shrink() does it: the same points of the picture. */
    bool grey(const AVFrame &f, Sheet &out)
    {
        const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(f.format));
        if (!d || f.width < 2 || f.height < 2)
            return false;
        const std::uint8_t *data = f.data[0];
        std::ptrdiff_t row = f.linesize[0];
        int bytes = d->comp[0].step, from = d->comp[0].offset, shift = d->comp[0].shift + d->comp[0].depth - 8;
        bool deep = d->comp[0].depth > 8;
        if (d->flags & (AV_PIX_FMT_FLAG_RGB | AV_PIX_FMT_FLAG_PAL | AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_BITSTREAM | AV_PIX_FMT_FLAG_HWACCEL)) {
            m_scaler.reset(sws_getCachedContext(m_scaler.release(), f.width, f.height, AVPixelFormat(f.format), f.width, f.height,
                                                AV_PIX_FMT_GRAY8, SWS_POINT, nullptr, nullptr, nullptr));
            m_grey.resize(std::size_t(f.width) * std::size_t(f.height));
            std::uint8_t *to[4] = {m_grey.data()};
            const int lines[4] = {f.width};
            if (!m_scaler || sws_scale(m_scaler.get(), f.data, f.linesize, 0, f.height, to, lines) <= 0)
                return false;
            data = m_grey.data(), row = f.width, bytes = 1, from = 0, shift = 0, deep = false;
        }
        constexpr int kEach = 4;
        out.resize(std::size_t(kMoveW * kMoveH));
        for (int y = 0; y < kMoveH; ++y)
            for (int x = 0; x < kMoveW; ++x) {
                int sum = 0;
                for (int j = 0; j < kEach; ++j)
                    for (int i = 0; i < kEach; ++i) {
                        const int px = std::min(f.width - 1, int((x + (i + 0.5) / kEach) * f.width / kMoveW));
                        const int py = std::min(f.height - 1, int((y + (j + 0.5) / kEach) * f.height / kMoveH));
                        const std::uint8_t *p = data + py * row + std::ptrdiff_t(px) * bytes + from;
                        sum += deep ? ((p[0] | p[1] << 8) >> shift) & 255 : p[0];
                    }
                out[std::size_t(y * kMoveW + x)] = float(sum) / (kEach * kEach * 255.0f);
            }
        return true;
    }

    FormatPtr m_format;
    CodecPtr m_codec;
    FramePtrAv m_frame{av_frame_alloc()};
    PacketPtr m_packet{av_packet_alloc()};
    ScalerPtr m_scaler;
    std::vector<std::uint8_t> m_grey;
    int m_stream = -1;
    std::vector<std::int64_t> m_at;
    std::vector<double> m_times;
};

float between(const Small &a, const Small &b)
{
    float sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        sum += std::abs(a[i] - b[i]);
    return sum / float(a.size());
}

} // namespace

std::vector<double> find_cuts(const QString &path, double from, double to, double fps, double sensitivity, const Watch &watch)
{
    FrameReader reader(path);
    fps = fps > 0 ? fps : 25;
    std::vector<double> times;
    std::vector<float> step, over; /* from the one before, and across it: a flash comes back */
    Small before{}, last{};
    std::uint64_t serial = 0;
    for (qint64 i = 0;; ++i) {
        const double at = from + (i + 0.5) / fps;
        if (at >= to || watch.stopped())
            break;
        const FramePtr frame = reader.frame(at, true);
        if (!frame)
            break;
        if (frame->serial == serial)
            continue;
        serial = frame->serial;
        const Small now = small_of(*frame);
        step.push_back(times.empty() ? 0 : between(last, now));
        over.push_back(times.size() < 2 ? 1 : between(before, now));
        times.push_back(frame->time);
        before = last;
        last = now;
        if (i % 25 == 0)
            watch.say((at - from) / std::max(0.001, to - from));
    }
    const float enough = float(0.20 - 0.16 * std::clamp(sensitivity, 0.0, 1.0));
    std::vector<double> cuts;
    double lately = -1;
    for (std::size_t i = 1; i < times.size(); ++i) {
        if (step[i] < enough || (i + 1 < times.size() && over[i + 1] < enough * 0.6f))
            continue;
        /* More than what goes on around it: fast pans are not cuts. */
        float around = 0;
        int count = 0;
        for (std::size_t j = i > 8 ? i - 8 : 1; j < std::min(times.size(), i + 9); ++j)
            if (j != i) {
                around += step[j];
                ++count;
            }
        if (count && step[i] < 2.5f * around / float(count))
            continue;
        if (lately >= 0 && times[i] - lately < 0.25)
            continue;
        lately = times[i];
        cuts.push_back(times[i]);
    }
    return cuts;
}

std::vector<Interest> find_interest(const QString &path, double from, double to, const Watch &watch)
{
    FrameReader reader(path);
    std::vector<Interest> out;
    Small last{};
    bool any = false;
    constexpr double kEach = 0.25;
    for (double at = from + 0.02; at < to && !watch.stopped(); at += kEach) {
        const FramePtr frame = reader.frame(at, true);
        if (!frame)
            break;
        const Small now = small_of(*frame);
        double sum = 1e-6, x = 0.5e-6, y = 0.5e-6;
        for (int j = 1; j < kH - 1; ++j)
            for (int i = 1; i < kW - 1; ++i) {
                const std::size_t p = std::size_t(j * kW + i);
                const double edge = std::abs(now[p + 1] - now[p - 1]) + std::abs(now[p + kW] - now[p - kW]);
                const double moved = any ? std::abs(now[p] - last[p]) : 0;
                /* What moves counts most; then detail, near the middle. */
                const double cx = (i + 0.5) / kW, cy = (j + 0.5) / kH;
                const double middle = std::exp(-((cx - 0.5) * (cx - 0.5) * 3 + (cy - 0.45) * (cy - 0.45) * 2));
                double weight = (moved > 0.02 ? moved * 8 : 0) + edge * edge * middle;
                sum += weight;
                x += weight * cx;
                y += weight * cy;
            }
        last = now;
        any = true;
        out.push_back({at, x / sum, y / sum});
        watch.say((at - from) / std::max(0.001, to - from));
    }
    /* Like an operator: not at every twitch. */
    std::vector<Interest> calm = out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        double w = 0, x = 0, y = 0;
        for (std::size_t j = i > 6 ? i - 6 : 0; j < std::min(out.size(), i + 7); ++j) {
            const double k = std::exp(-std::pow((double(j) - double(i)) / 3, 2));
            w += k;
            x += k * out[j].x;
            y += k * out[j].y;
        }
        calm[i].x = x / w;
        calm[i].y = y / w;
    }
    return calm;
}

std::vector<bool> camera_moves(const QString &path, double from, double to, const Watch &watch, bool every)
{
    const qint64 first = qint64(std::floor(std::max(0.0, from) / kMoveStep)), last = std::max(first, qint64(std::floor(std::max(0.0, to) / kMoveStep)));
    static QMutex mutex;
    static QHash<QString, std::vector<bool>> known;
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(path).arg(QFileInfo(path).lastModified().toMSecsSinceEpoch()).arg(first).arg(last) + (every ? QStringLiteral("|every") : QString());
    {
        const QMutexLocker lock(&mutex);
        if (const auto it = known.constFind(key); it != known.cend())
            return *it;
    }
    std::vector<std::uint8_t> moves(std::size_t(last - first + 1), 0);
    /* Two seconds at a time, where even a slow movement shows, and the halves
     * of those in which something moved. Threads take some of them each, and
     * leave the processor to the rest of the program when it wants it. */
    constexpr qint64 kSteps = 4, kBlocks = 16;
    constexpr double kEnough = 0.15;
    const qint64 blocks = (last - first) / kSteps + 1;
    std::atomic<qint64> next{0}, done{0};
    std::mutex saying;
    const auto run = [&] {
        KeyPictures keys;
        const bool open = !every && keys.open(path);
        std::optional<FrameReader> reader;
        std::map<qint64, Sheet> kept; /* by step */
        const auto picture = [&](qint64 step) -> const Sheet & {
            const auto it = kept.find(step);
            if (it != kept.end())
                return it->second;
            Sheet sheet;
            const double time = double(step) * kMoveStep;
            if (const int key = open ? keys.nearest(time, 0.55) : -1; key < 0 || !keys.picture(key, sheet)) {
                if (!reader)
                    reader.emplace(path);
                sheet.clear();
                if (const FramePtr frame = reader->frame(time + 0.001, true); frame && !frame->data.empty()) {
                    sheet.resize(std::size_t(kMoveW * kMoveH));
                    shrink(*frame, kMoveW, kMoveH, 4, sheet.data());
                }
            }
            return kept[step] = std::move(sheet);
        };
        const auto stands = [&](qint64 a, qint64 b) {
            const Sheet &was = picture(a), &is = picture(b);
            return was.empty() || is.empty() || in_place(was, is) >= kEnough;
        };
        for (qint64 some; (some = next++) * kBlocks < blocks;)
            for (qint64 block = some * kBlocks; block < std::min(blocks, (some + 1) * kBlocks); ++block) {
                if (watch.stopped())
                    return;
                const qint64 from = first + block * kSteps, to = std::min(last + 1, from + kSteps), middle = (from + to) / 2;
                std::erase_if(kept, [&](const auto &one) { return one.first < from; });
                if (!stands(from, to)) {
                    const bool before = middle == from || stands(from, middle), after = middle == from || stands(middle, to);
                    /* Neither by itself: too slowly for a second to show it. */
                    for (qint64 i = from; i < to; ++i)
                        moves[std::size_t(i - first)] = before == after || (i < middle ? !before : !after);
                }
                const std::lock_guard guard(saying);
                watch.say(double(++done) / double(blocks));
            }
    };
    {
        std::vector<std::jthread> threads;
        const qint64 most = std::clamp<qint64>(std::thread::hardware_concurrency() / 3, 2, 6);
        for (qint64 i = 1; i < std::min(most, (blocks + kBlocks - 1) / kBlocks); ++i)
            threads.emplace_back([&run] {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                run();
            });
        run();
    }
    if (watch.stopped())
        return {};
    /* It only stops for a moment on its way, or is where it was by chance. */
    for (std::size_t i = 1, moved = moves.size(); i < moves.size(); ++i) {
        if (moves[i - 1])
            moved = i - 1;
        if (moves[i] && !moves[i - 1] && moved < i && i - moved - 1 <= std::size_t(kSteps))
            std::fill(moves.begin() + std::ptrdiff_t(moved), moves.begin() + std::ptrdiff_t(i), std::uint8_t(1));
    }
    const std::vector<bool> out(moves.begin(), moves.end());
    const QMutexLocker lock(&mutex);
    known.insert(key, out);
    return out;
}

} // namespace flux::vision
