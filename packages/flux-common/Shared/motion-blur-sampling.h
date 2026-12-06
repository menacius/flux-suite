#pragma once

#include <vector>

namespace flux::rendering {

struct MotionBlurSamplingRequest final {
    int configuredSamples = 8;
    double travelPixels = 0.0;
    double shutterStartSeconds = 0.0;
    double shutterEndSeconds = 0.0;
    bool imageLike = false;
    bool sourceChangesDuringShutter = false;
    bool realtime = false;
    int targetWidth = 1920;
    int targetHeight = 1080;
};

struct MotionBlurSamplingPlan final {
    std::vector<double> sampleTimes;
    int sampleCap = 2;
    bool renderSharpFrameOnly = false;
};

/* Shared temporal policy used by the GPU and compatibility render paths.
 * Samples are midpoint-distributed over the clamped shutter. The authored
 * sample count is the quality target; adaptive density fills fast-motion gaps
 * without allowing expensive changing-source rerenders to grow unchecked. */
MotionBlurSamplingPlan makeMotionBlurSamplingPlan(
    const MotionBlurSamplingRequest &request);

int motionBlurQualitySampleCount(int configuredSamples,
                                 double travelPixels,
                                 double samplesPerPixel,
                                 int sampleCap);

/* One pass of the multi-pass shutter integral: every output pixel averages
 * `taps` images of the previous pass, spaced `stride` sample steps apart. */
struct MotionBlurIntegrationPass final {
    int taps = 1;
    int stride = 1;
};

struct MotionBlurIntegrationPlan final {
    int sampleCount = 1;
    std::vector<MotionBlurIntegrationPass> passes;
};

/* Constant screen-space motion factorizes: N shutter samples are produced by
 * chaining passes of at most four taps whose tap counts multiply to N. N is
 * the requested count rounded up to 16, 32 or 64, so 64 exposures cost twelve
 * texture reads per pixel instead of 64 layer draws. */
MotionBlurIntegrationPlan makeMotionBlurIntegrationPlan(int requestedSamples);

} // namespace flux::rendering
