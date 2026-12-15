#include <iostream>
#include <string>

#include "source_bundle_reader.h"

/* Counts failures itself: assert() is compiled out in release test builds. */
namespace {
int failures = 0;

void require(const std::string &source, const char *needle)
{
    if (source.find(needle) == std::string::npos) {
        std::cerr << "missing: " << needle << '\n';
        ++failures;
    }
}
void reject(const std::string &source, const char *needle)
{
    if (source.find(needle) != std::string::npos) {
        std::cerr << "unexpected: " << needle << '\n';
        ++failures;
    }
}
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        std::cerr << "expected: registry title-source cache-manager shader\n";
        return 2;
    }
    const std::string registry = read_file(argv[1]);
    const std::string title_source = read_file(argv[2]);
    const std::string cache_manager = read_file(argv[3]);
    const std::string shader = read_file(argv[4]);

    /* The data file is the only copy of the shader. */
    reject(registry, "kEmbeddedLensFlareEffect");

    require(title_source, "fxm::flare::effect_definition(*resolved.source)");
    require(title_source, "flare_renderer->accumulate(");
    require(title_source, "flare_renderer->bind_composite(");
    require(title_source, "Lens flare GPU pass active passes=%1");
    require(title_source, "Lens flare Draw technique executed no passes");
    reject(title_source, "set_effect_float_param(effect, \"ghostCount\"");
    require(cache_manager, "v90-natural-flare-scene-lights");

    for (const char *technique : {"technique Glow", "technique Streak", "technique Burst",
                                  "technique Ghost", "technique Ring", "technique Hoop",
                                  "technique Caustic", "technique Sparkle", "technique Dirt",
                                  "technique Blur", "technique Draw"})
        require(shader, technique);
    require(shader, "//FXM_BLEND_MODES");
    require(shader, "uniform texture2d elementTexture;");
    reject(shader, "discard;");

    if (failures)
        return 1;
    std::cout << "lens flare runtime contract: PASS\n";
    return 0;
}
