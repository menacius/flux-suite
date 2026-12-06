from pathlib import Path
import re
from support.flux_version import development_version as flux_development_version
root = Path(__file__).resolve().parents[1]
cmake = (root / 'CMakeLists.txt').read_text(encoding='utf-8')
bootstrap = (root / 'cmake' / 'BootstrapQtWebSockets.cmake').read_text(encoding='utf-8')
assert flux_development_version() >= 110
assert 'include(ExternalProject)' in bootstrap
assert 'ExternalProject_Add(obs_fxm_qtwebsockets_external' in bootstrap
assert 'FetchContent_MakeAvailable' not in bootstrap
assert 'FetchContent_MakeAvailable(qtwebsockets)' not in bootstrap
assert 'GIT_TAG "${_qtws_tag}"' in bootstrap
assert 'CMAKE_PREFIX_PATH=${_qt6_prefix}' in bootstrap
assert 'QT_BUILD_EXAMPLES=OFF' in bootstrap
assert 'QT_BUILD_TESTS=OFF' in bootstrap
assert 'BUILD_BYPRODUCTS "${_qtws_library}"' in bootstrap
assert 'add_library(Qt6::WebSockets ALIAS obs_fxm_qt6_websockets)' in bootstrap
assert 'add_dependencies(obs_fxm_qt6_websockets obs_fxm_qtwebsockets_external)' in bootstrap
print('Qt6 WebSockets isolated bootstrap contract passed')
