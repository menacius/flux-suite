import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def read(path):
    return (ROOT / path).read_text(encoding="utf-8")

def test_extrusion_switch_uses_public_qt_base_type_in_header():
    header = read("src/editor/properties-panel.h")
    popup = read("src/editor/properties-panel/popup-state.inc")
    assert "QCheckBox       *chk_geometry_extrusion_ = nullptr;" in header
    assert "FxmSwitch       *chk_geometry_extrusion_" not in header
    assert "new FxmSwitch" in popup

def test_development_version_301():
    assert int(re.search(r'#define FXM_DEVELOPMENT_VERSION "(\d+)"', read("src/core/build-info.h")).group(1)) >= 301
    assert int(re.search(r'OBS_FXM_DEVELOPMENT_VERSION "(\d+)"', read("CMakeLists.txt")).group(1)) >= 301
