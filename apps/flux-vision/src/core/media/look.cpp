#include "look.h"

#include "frame-reader.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace flux::vision {

namespace {

constexpr int kW = 64, kH = 36;
using Small = std::array<float, kW * kH>;

/* The brightness of the picture, small, 0..1. */
Small small_of(const VideoFrame &f)
{
    Small out{};
    const auto luma = [&](std::uint32_t x, std::uint32_t y) -> float {
        const std::size_t at = std::size_t(y) * f.width + x;
        switch (f.format) {
        case DXGI_FORMAT_NV12: return f.data[at] / 255.0f;
        case DXGI_FORMAT_P010: return f.data[at * 2 + 1] / 255.0f;
        case DXGI_FORMAT_R16G16B16A16_UNORM: return f.data[at * 8 + 3] / 255.0f;
        default: return f.data[at * 4 + 1] / 255.0f;
        }
    };
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            /* Nine points of the cell. */
            float sum = 0;
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i)
                    sum += luma(std::min(f.width - 1, std::uint32_t((x + (i + 0.5) / 3) * f.width / kW)),
                                std::min(f.height - 1, std::uint32_t((y + (j + 0.5) / 3) * f.height / kH)));
            out[std::size_t(y * kW + x)] = sum / 9;
        }
    return out;
}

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

} // namespace flux::vision
