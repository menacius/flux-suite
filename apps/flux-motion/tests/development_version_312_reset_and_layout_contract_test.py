import re
from pathlib import Path
root = Path(__file__).resolve().parents[1]
cmake=(root/'CMakeLists.txt').read_text(encoding="utf-8")
build=(root/'src/core/build-info.h').read_text(encoding="utf-8")
helpers=(root/'src/editor/title-editor-internal/widget-property-helpers.inc').read_text(encoding="utf-8")
layout=(root/'src/editor/title-editor/panels-colors.inc').read_text(encoding="utf-8")
props=(root/'../../packages/flux-common/Shared/rendering-engine/title-source/source-registration.inc').read_text(encoding="utf-8")
assert int(re.search(r'OBS_FXM_DEVELOPMENT_VERSION "(\d+)"', cmake).group(1)) >= 312
assert int(re.search(r'#define FXM_DEVELOPMENT_VERSION "(\d+)"', build).group(1)) >= 312
assert 'kEditorLayoutVersion = 8' in helpers
assert 'splitDockWidget(tools_dock_, editor_audio_dock_, Qt::Horizontal)' in layout
assert 'splitDockWidget(editor_audio_dock_, utility_anchor, Qt::Horizontal)' in layout
assert 'addDockWidget(Qt::RightDockWidgetArea, layer_props_dock_)' in layout
assert 'addDockWidget(Qt::BottomDockWidgetArea, timeline_dock_)' in layout
assert 'Reset All Flux Motion Settings' in props
assert 'source_reset_all_settings_clicked' in props
assert 'removeRecursively' in props
