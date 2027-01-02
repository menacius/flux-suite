#include "time-stretch.h"

#include <algorithm>
#include <cmath>

namespace flux::broadcaster::media {

namespace {

constexpr std::int64_t kHop = 480;    /* output step, and the cross-fade */
constexpr std::int64_t kSearch = 360; /* how far a piece may be moved */

} // namespace

void TimeStretch::reset()
{
    m_in.clear();
    m_tail.clear();
    m_dropped = 0;
    m_last = -1;
    m_next = 0;
}

void TimeStretch::process(const float *samples, std::uint32_t frames, double speed, std::vector<float> &out)
{
    m_in.insert(m_in.end(), samples, samples + std::size_t(frames) * 2);
    for (;;) {
        const std::int64_t have = m_dropped + std::int64_t(m_in.size() / 2);
        const std::int64_t nominal = std::llround(m_next);
        const std::int64_t natural = m_last + kHop;
        if (have < std::max(nominal + kSearch, m_last < 0 ? 0 : natural) + 2 * kHop)
            break;
        const auto at = [this](std::int64_t frame) { return m_in.data() + std::size_t(frame - m_dropped) * 2; };
        std::int64_t chosen = nominal;
        if (m_last >= 0) {
            double best = -1e300;
            const float *want = at(natural);
            const std::int64_t from = std::max(m_dropped, nominal - kSearch);
            for (std::int64_t candidate = from; candidate <= nominal + kSearch; ++candidate) {
                const float *got = at(candidate);
                double dot = 0, energy = 1e-9;
                for (std::int64_t i = 0; i < kHop; i += 2) {
                    const float a = got[i * 2] + got[i * 2 + 1];
                    dot += double(a) * (want[i * 2] + want[i * 2 + 1]);
                    energy += double(a) * a;
                }
                const double score = dot / std::sqrt(energy);
                if (score > best) {
                    best = score;
                    chosen = candidate;
                }
            }
        }
        const float *piece = at(chosen);
        for (std::int64_t i = 0; i < kHop; ++i) {
            /* The very first piece starts as it is. */
            const float in = m_tail.empty() ? 1.0f : float(i) / float(kHop);
            for (int c = 0; c < 2; ++c) {
                const float old = m_tail.empty() ? 0.0f : m_tail[std::size_t(i * 2 + c)];
                out.push_back(piece[i * 2 + c] * in + old * (1.0f - in));
            }
        }
        m_tail.assign(piece + kHop * 2, piece + kHop * 4);
        m_last = chosen;
        m_next += double(kHop) * speed;
        const std::int64_t keep = std::min(m_last + kHop, std::llround(m_next) - kSearch);
        if (keep - m_dropped > 4800) {
            m_in.erase(m_in.begin(), m_in.begin() + std::ptrdiff_t(keep - m_dropped) * 2);
            m_dropped = keep;
        }
    }
}

} // namespace flux::broadcaster::media
