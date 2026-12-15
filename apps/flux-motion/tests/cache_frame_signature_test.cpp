#include "cache-frame-signature.h"

#include <cstdio>

using namespace fxm::cache_signature;

static int failures = 0;

static void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}

static LayerChunk layer(const char *bytes, double in, double out)
{
    LayerChunk result;
    result.chunk.bytes = bytes;
    result.in_time = in;
    result.out_time = out;
    return result;
}

static Track track(std::vector<double> times, std::vector<const char *> values)
{
    Track result;
    for (size_t i = 0; i < times.size(); ++i) {
        result.times.push_back(times[i]);
        result.values.push_back(values[i]);
        result.keys.push_back(QByteArray::number(times[i]) + ':' + values[i]);
        result.reach.push_back(0);
    }
    return result;
}

static bool same(const Source &a, const Source &b, double time)
{
    return frame_digest(a, time) == frame_digest(b, time);
}

int main()
{
    Source base;
    base.layers = {layer("background", 0.0, 10.0), layer("short", 2.0, 4.0)};

    Source edited = base;
    edited.layers[1] = layer("short-edited", 2.0, 4.0);
    check(same(base, edited, 1.0), "frame before an edited layer is kept");
    check(!same(base, edited, 3.0), "frame inside an edited layer changes");
    check(same(base, edited, 6.0), "frame after an edited layer is kept");

    Source trimmed = base;
    trimmed.layers[1].out_time = 5.0;
    check(same(base, trimmed, 3.0), "trim keeps the frames already covered");
    check(!same(base, trimmed, 4.0), "trim landing on a frame changes it");
    check(!same(base, trimmed, 4.5), "trim changes the added frames");

    Source referenced = base;
    referenced.layers[0].visible = false;
    referenced.layers[1].references = {0};
    Source referenced_edit = referenced;
    referenced_edit.layers[0].chunk = Chunk{};
    referenced_edit.layers[0].chunk.bytes = "matte-edited";
    check(!same(referenced, referenced_edit, 3.0), "a hidden matte still counts");
    check(same(referenced, referenced_edit, 6.0), "unused matte does not count");

    Source animated;
    animated.layers = {layer("moving", 0.0, 10.0)};
    animated.layers[0].chunk.tracks = {
        {2, track({1.0, 2.0, 3.0, 4.0}, {"a", "b", "c", "d"})}};
    Source last_key = animated;
    last_key.layers[0].chunk.tracks[0].second =
        track({1.0, 2.0, 3.0, 4.0}, {"a", "b", "c", "e"});
    check(same(animated, last_key, 0.5), "held first value is kept");
    check(same(animated, last_key, 2.5), "earlier segment is kept");
    check(!same(animated, last_key, 3.5), "segment using the key changes");
    check(!same(animated, last_key, 6.0), "held last value changes");

    /* A property holding one value hashes like one that was never animated. */
    Source constant;
    constant.layers = {layer("moa" "ving", 0.0, 10.0)};
    constant.layers[0].chunk.bytes = "moHaving";
    check(same(animated, constant, 0.5), "hold equals the constant form");

    Source shifted = animated;
    shifted.layers[0].in_time = 0.5;
    check(same(animated, shifted, 6.0), "held value survives moving the layer");
    check(!same(animated, shifted, 2.7), "moving the layer retimes the animation");

    return failures == 0 ? 0 : 1;
}
