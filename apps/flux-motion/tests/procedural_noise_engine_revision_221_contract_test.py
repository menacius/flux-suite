#!/usr/bin/env python3
"""Current procedural Noise contract retained under the historical 221 test name."""
import re
from pathlib import Path
import json
from support.flux_version import development_version as flux_development_version
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parent))
import _localized_source  # noqa: F401  (user-visible text lives in en-US.ini)
ROOT=Path(__file__).resolve().parents[1]
def read(p): return (ROOT/p).read_text(encoding="utf-8")
cmake=read("CMakeLists.txt"); build=read("src/core/build-info.h"); schema=read("Core/title-serialization-schema.h")
runtime=read("src/effects/effect-runtime.cpp"); defaults=read("src/effects/effect-preset-catalog.cpp")
shader=read("data/effect-transitions/shaders/noise/noise.effect"); panel=read("src/effects/effects-panel.cpp")
loader=read("src/core/title-data.cpp"); manifest=json.loads(read("tests/test-suite-manifest.json"))
assert flux_development_version() >= 243
assert flux_development_version() >= 243
assert int(re.search(r'kCurrentDevelopmentVersion\s*=\s*(\d+)', schema).group(1)) >= 243 and 'case 221:' in schema and 'case 224:' in schema and 'case 225:' in schema
assert manifest["development_version"] >= 243
assert '"fxm.builtin.noise"' in runtime and 'true, 4, LayerEffectSpace::LayerSpace' in runtime
assert 'effect.effect_profile = 3; /* Clouds / fBM */' in defaults and 'case LayerEffectType::Grain:' in defaults
for profile in ("Fine Grain","Film Grain","Digital Sensor","Clouds / fBM","Turbulence","Ridged","Cellular","Blue-noise Dither"):
    assert profile in panel
assert "NoiseEngineLegacy" not in panel and "NoiseEngineProcedural" not in panel
assert "noiseVersion" not in shader and "legacy_profile" not in shader
for fn in ("gradient_noise","cellular","fractal","blue"):
    assert fn in shader
assert "effect.extension_schema_version < descriptor->schema_version" in loader
print("Current procedural Noise/Grain schema-4 contract passed")
