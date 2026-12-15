#include "cue-motion-keyframes.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using fxm::cue_motion::Window;
using nlohmann::json;

static void expect_span(const Window &window, double start, double end, const char *what)
{
    if (std::abs(window.start() - start) < 1e-9 && std::abs(window.end() - end) < 1e-9)
        return;
    std::fprintf(stderr, "%s: got %g..%g, expected %g..%g\n", what,
                 window.start(), window.end(), start, end);
    std::exit(1);
}

static json key(double time, double value)
{
    return {{"time", time}, {"value", value}, {"easing", 0}};
}

int main()
{
    /* Two changing layers: the window runs from the first move to the last. */
    Window intro(0.0, 2.0);
    include_keyframes(intro, {{"opacity", {{"keyframes", {key(1.2, 0), key(1.6, 1)}}}}},
                      0.0, 0.0, 5.0);
    include_keyframes(intro, {{"x", {{"keyframes", {key(0.4, 0), key(0.8, 9)}}}}},
                      1.0, 1.0, 5.0);
    expect_span(intro, 1.2, 1.8, "two layers");

    /* Keys holding one value are not motion. */
    Window still(0.0, 2.0);
    include_keyframes(still, {{"x", {{"keyframes", {key(0.0, 3), key(1.0, 3)}}}}},
                      0.0, 0.0, 5.0);
    expect_span(still, 0.0, 0.0, "held value");

    /* Outro phase: motion is clipped to the range after the hold point. */
    Window outro(3.0, 5.0);
    include_keyframes(outro, {{"x", {{"keyframes", {key(0.0, 0), key(1.0, 1),
                                                    key(3.5, 1), key(4.0, 0)}}}}},
                      0.0, 0.0, 5.0);
    expect_span(outro, 3.5, 4.0, "outro");

    /* Text animator keys count from their own offset. */
    Window animator(0.0, 4.0);
    include_keyframes(animator,
                      {{"animators", json::array({json{{"local_time_offset", 1.0},
                          {"amount", {{"keyframes", {key(0.0, 0), key(0.5, 1)}}}}}})}},
                      0.0, 0.0, 5.0);
    expect_span(animator, 1.0, 1.5, "animator offset");

    /* A discrete key is a single step. */
    Window discrete(0.0, 2.0);
    include_keyframes(discrete, {{"camera", {{"keyframes", {
        json{{"time", 0.0}, {"value", "a"}}, json{{"time", 1.0}, {"value", "b"}}}}}}},
                      0.0, 0.0, 5.0);
    expect_span(discrete, 1.0, 1.0 + fxm::cue_motion::kStepSeconds, "discrete");

    /* Layer edges on the phase boundary change nothing. */
    Window edges(0.0, 2.0);
    edges.include_step(0.0);
    edges.include_step(2.0);
    expect_span(edges, 0.0, 0.0, "edges");
    edges.include_all();
    expect_span(edges, 0.0, 2.0, "unbounded");
    return 0;
}
