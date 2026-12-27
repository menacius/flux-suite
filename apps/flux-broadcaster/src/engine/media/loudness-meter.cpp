#include "loudness-meter.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace flux::broadcaster::media {

namespace {

constexpr std::uint32_t kStepFrames = 4800; /* 100 ms at 48 kHz */

double lufs(double meanSquare)
{
    return meanSquare > 1e-12 ? -0.691 + 10.0 * std::log10(meanSquare) : -70.0;
}

} // namespace

double LoudnessMeter::Stage::run(int channel, double x)
{
    const double y = b0 * x + z1[channel];
    z1[channel] = b1 * x - a1 * y + z2[channel];
    z2[channel] = b2 * x - a2 * y;
    return y;
}

/* The two K-weighting stages for 48 kHz, as given in BS.1770. */
LoudnessMeter::LoudnessMeter()
    : m_shelf{1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585},
      m_highPass{1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621}
{
}

void LoudnessMeter::add(const float *samples, std::uint32_t frames)
{
    for (std::uint32_t i = 0; i < frames; ++i) {
        for (int c = 0; c < 2; ++c) {
            const double k = m_highPass.run(c, m_shelf.run(c, samples[std::size_t(i) * 2 + std::size_t(c)]));
            m_stepSum += k * k;
        }
        if (++m_stepFrames == kStepFrames)
            finishBlock();
    }
}

void LoudnessMeter::finishBlock()
{
    m_steps.push_back(m_stepSum / kStepFrames);
    m_stepSum = 0.0;
    m_stepFrames = 0;
    while (m_steps.size() > 30)
        m_steps.pop_front();

    const auto mean = [&](std::size_t count) {
        count = std::min(count, m_steps.size());
        return std::accumulate(m_steps.end() - std::ptrdiff_t(count), m_steps.end(), 0.0) / double(count);
    };
    if (m_steps.size() >= 4) {
        const double block = mean(4);
        m_value.momentary = lufs(block);
        m_blocks.push_back(block);
    }
    m_value.shortTerm = m_steps.size() >= 30 ? lufs(mean(30)) : m_value.momentary;

    /* Integrated: blocks above -70 LUFS, then those above 10 LU under their mean. */
    double sum = 0.0;
    std::size_t count = 0;
    for (double block : m_blocks)
        if (lufs(block) > -70.0) {
            sum += block;
            ++count;
        }
    if (count == 0)
        return;
    const double relative = lufs(sum / double(count)) - 10.0;
    sum = 0.0;
    count = 0;
    for (double block : m_blocks)
        if (lufs(block) > -70.0 && lufs(block) > relative) {
            sum += block;
            ++count;
        }
    m_value.integrated = count ? lufs(sum / double(count)) : -70.0;
    /* About 10 hours of blocks; older ones fold into nothing more. */
    if (m_blocks.size() > 360000)
        m_blocks.erase(m_blocks.begin(), m_blocks.begin() + 36000);
}

void LoudnessMeter::resetIntegrated()
{
    m_blocks.clear();
    m_value.integrated = -70.0;
}

} // namespace flux::broadcaster::media
