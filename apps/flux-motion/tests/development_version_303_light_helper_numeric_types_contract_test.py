import re
from pathlib import Path
from support.flux_version import development_version as flux_development_version

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "src/canvas/canvas-preview/editor-3d-tools.inc").read_text(encoding="utf-8")
cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
header = (ROOT / "src/core/build-info.h").read_text(encoding="utf-8")

# The helpers are lines in the scene, seen through the view's camera: their
# sizes are doubles in the scene's own units.
wire = (ROOT / "src/canvas/canvas-preview/wire-view.inc").read_text(encoding="utf-8")
assert 'const double radius = std::tan(qDegreesToRadians(' in source
assert 'const double length = aim.length();' in source
assert 'double pixel(const QVector3D &world) const' in wire
assert flux_development_version() >= 303
assert flux_development_version() >= 303
