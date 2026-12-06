#include "motion-blur-sampling.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <vector>

int main()
{
    using namespace flux::rendering;
    MotionBlurSamplingRequest request;
    request.configuredSamples = 8;
    request.travelPixels = 40.0;
    request.shutterStartSeconds = 1.0;
    request.shutterEndSeconds = 1.0 + 1.0 / 60.0;
    request.imageLike = true;
    request.realtime = true;
    request.targetWidth = 3840;
    request.targetHeight = 2160;
    const MotionBlurSamplingPlan plan = makeMotionBlurSamplingPlan(request);
    assert(!plan.renderSharpFrameOnly);
    assert(plan.sampleTimes.size() == 32); // 4K real-time image cap
    assert(plan.sampleTimes.front() > request.shutterStartSeconds);
    assert(plan.sampleTimes.back() < request.shutterEndSeconds);

    request.travelPixels = 0.0;
    const MotionBlurSamplingPlan stationary = makeMotionBlurSamplingPlan(request);
    assert(stationary.renderSharpFrameOnly);
    assert(stationary.sampleTimes.empty());

    /* Multi-pass integration must visit every shutter sample exactly once. */
    for (const int requested : {12, 16, 17, 32, 40, 64, 200}) {
        const MotionBlurIntegrationPlan integration =
            makeMotionBlurIntegrationPlan(requested);
        assert(integration.sampleCount == 16 || integration.sampleCount == 32 ||
               integration.sampleCount == 64);
        assert(integration.sampleCount >= (requested < 64 ? requested : 64));
        std::vector<int> offsets{0};
        for (const MotionBlurIntegrationPass &pass : integration.passes) {
            assert(pass.taps >= 2 && pass.taps <= 4);
            std::vector<int> next;
            for (const int offset : offsets)
                for (int tap = 0; tap < pass.taps; ++tap)
                    next.push_back(offset + tap * pass.stride);
            offsets = next;
        }
        std::sort(offsets.begin(), offsets.end());
        assert(static_cast<int>(offsets.size()) == integration.sampleCount);
        for (int i = 0; i < integration.sampleCount; ++i)
            assert(offsets[static_cast<std::size_t>(i)] == i);
    }

    assert(motionBlurQualitySampleCount(8, 20.0, 2.25, 96) == 46);
    assert(motionBlurQualitySampleCount(8, 20.0, 1.5, 96) == 31);
    return 0;
}
