#include "loudness.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace flux::vision {

double loudness_of(const float *samples, std::size_t frames)
{
    /* The two filters of the K weighting at 48 kHz. */
    struct Filter {
        double b0, b1, b2, a1, a2;
        double z1 = 0, z2 = 0;
        double run(double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    constexpr std::size_t kPart = 4800; /* 100 ms; a block is four of them */
    std::vector<double> parts(frames / kPart, 0.0);
    for (int channel = 0; channel < 2; ++channel) {
        Filter shelf{1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585};
        Filter high{1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
        for (std::size_t i = 0; i < parts.size() * kPart; ++i) {
            const double v = high.run(shelf.run(samples[i * 2 + std::size_t(channel)]));
            parts[i / kPart] += v * v;
        }
    }
    std::vector<double> blocks;
    for (std::size_t i = 0; i + 4 <= parts.size(); ++i)
        blocks.push_back((parts[i] + parts[i + 1] + parts[i + 2] + parts[i + 3]) / (4.0 * kPart));
    if (blocks.empty() && !parts.empty()) {
        double all = 0;
        for (const double p : parts)
            all += p;
        blocks.push_back(all / double(parts.size() * kPart));
    }
    const auto level = [](double power) { return -0.691 + 10 * std::log10(std::max(power, 1e-12)); };
    const auto mean = [&](double above) {
        double sum = 0;
        int count = 0;
        for (const double b : blocks)
            if (level(b) > above) {
                sum += b;
                ++count;
            }
        return count ? sum / count : 0.0;
    };
    const double first = mean(-70);
    return first > 0 ? level(mean(level(first) - 10)) : -100;
}

double peak_of(const float *samples, std::size_t frames)
{
    float highest = 0;
    for (std::size_t i = 0; i < frames * 2; ++i)
        highest = std::max(highest, std::abs(samples[i]));
    return 20 * std::log10(std::max(1e-6, double(highest)));
}

} // namespace flux::vision
