import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
build = (root / "src/core/build-info.h").read_text(encoding="utf-8")
schema = (root / "Core/title-serialization-schema.h").read_text(encoding="utf-8")
readme = (root / "README.md").read_text(encoding="utf-8")
changelog = (root / "docs/CHANGELOG.md").read_text(encoding="utf-8")

assert int(re.search(r'OBS_FXM_DEVELOPMENT_VERSION "(\d+)"', cmake).group(1)) >= 243
assert int(re.search(r'#define FXM_DEVELOPMENT_VERSION "(\d+)"', build).group(1)) >= 243
assert int(re.search(r'kCurrentDevelopmentVersion\s*=\s*(\d+)', schema).group(1)) >= 243
assert 'case 211:' in schema
assert '## Development Version 211 — Compatibility and Regression Completion' in changelog

print("Development Version 211 compatibility/regression contract passed")
