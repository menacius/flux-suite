from pathlib import Path
import json
import math
import re


ROOT = Path(__file__).resolve().parents[1]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


cmake = read("CMakeLists.txt")
build = read("src/core/build-info.h")
manifest = json.loads(read("tests/test-suite-manifest.json"))
session = read("../../packages/flux-common/Shared/rendering-engine/title-source/gpu-masks-groups-cache.inc")
lifecycle = read("../../packages/flux-common/Shared/rendering-engine/title-source/gpu-session-lifecycle.inc")
shader = read("../../packages/flux-common/Shared/rendering-engine/title-source/gpu-effects-transitions.inc")
presentation = read("../../packages/flux-common/Shared/rendering-engine/title-source/gpu-presentation-readback.inc")
cache_abi = read("src/cache/cache-manager/visual-hash-keying.inc")


cmake_version = int(re.search(
    r'OBS_FXM_DEVELOPMENT_VERSION "(\d+)"', cmake
).group(1))
build_version = int(re.search(
    r'FXM_DEVELOPMENT_VERSION "(\d+)"', build
).group(1))
assert cmake_version >= 384
assert build_version >= 384
assert manifest["development_version"] >= 384
contract = (
    "tests/development_version_384_restored_3d_shadow_visibility_"
    "contract_test.py"
)
assert contract in manifest["areas"]["editor_gui"]["python"]
assert contract in manifest["areas"]["rendering_2d_3d"]["python"]

# Every blocker search includes the centre ray, so a thin caster cannot fall
# between the sparse taps and leave a lit hole. Emitters smaller than a texel
# skip the search and go straight to the filter.
planar = shader[
    shader.index("float planar_shadow_visibility("):
    shader.index("int point_shadow_face_index(")
]
point = shader[
    shader.index("float point_shadow_visibility("):
    shader.index("float shadow_visibility(")
]
assert "float2 blockers = planar_blocker_sample(shadowIndex, uv," in planar
assert "float2 blockers = point_blocker_sample(" in point
assert "if (physicalSearchAngular > texelAngle)" in point

# Authored softness is independent of the map resolution, and every comparison
# is filtered so edges do not follow the texel grid.
for token in (
    "float manualUv = max(softness, 0.0) * 2.0 / 2048.0;",
    "float manualAngular = max(softness, 0.0) * 2.0 / 1024.0;",
    "float planar_shadow_compare(",
    "float point_shadow_compare(",
):
    assert token in shader
assert "return 1.0;" in shader[
    shader.index("float sample_planar_shadow_depth("):
    shader.index("float2 shadow_disk_offset(")
]

# R32F remains the high-precision primary target. If an OBS backend cannot
# begin that color/depth combination, the same numeric R-channel contract is
# retried in RGBA16F instead of permanently setting shadowEnabled=0.
for token in (
    "std::array<bool, 4> shadow_target_uses_rgba16f",
    "GS_R32F, GS_Z24_S8",
    "GS_RGBA16F, GS_Z24_S8",
    "auto begin_shadow_target = [&]()",
    "primary=R32F fallback=RGBA16F result=success",
    "stage=map-build slot=%1 result=",
    'QStringLiteral("target-unavailable")',
    "reason=%2 light=%3 type=%4",
):
    assert token in session or token in lifecycle

# Geometry from the supplied 3d test title. The Point light/caster projection
# overlaps a visible band at the top of the white receiver; a fully lit result
# is therefore not a valid interpretation of this fixture.
light = (646.0, 735.0, -188.0)
caster = (715.5234582747621, 534.7395771784636, -73.0)
receiver_z = 48.0
caster_size = (145.54054260253906, 139.73423767089844)
receiver_center_y = 604.5358209570807
receiver_height = 405.4053955078125
projection = (receiver_z - light[2]) / (caster[2] - light[2])
shadow_y = light[1] + projection * (caster[1] - light[1])
shadow_half_height = projection * caster_size[1] * 0.5
receiver_top = receiver_center_y - receiver_height * 0.5
overlap_height = shadow_y + shadow_half_height - receiver_top
assert math.isclose(projection, 236.0 / 115.0, rel_tol=1.0e-9)
assert overlap_height > 60.0

assert "v36-restored-3d-shadow-visibility" in presentation
assert "v63-restored-3d-shadow-visibility" in cache_abi

print("Development Version 384 restored 3D shadow visibility contract: PASS")
