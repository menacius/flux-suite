cmake_minimum_required(VERSION 3.24)
if(NOT DEFINED FLUX_REPOSITORY_ROOT)
    get_filename_component(FLUX_REPOSITORY_ROOT
        "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
set(FLUX_SUITE_COMMON_DIR "${FLUX_REPOSITORY_ROOT}/packages/flux-common"
    CACHE PATH "Flux Suite shared sources and resources")
include("${FLUX_REPOSITORY_ROOT}/cmake/FluxVersion.cmake")
flux_read_version("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt"
                  FLUX_BROADCASTER_VERSION_LABEL)
flux_extract_numeric_version("${FLUX_BROADCASTER_VERSION_LABEL}"
                             FLUX_BROADCASTER_NUMERIC_VERSION)
project(flux-broadcaster VERSION ${FLUX_BROADCASTER_NUMERIC_VERSION} LANGUAGES CXX)
flux_extract_semver("${FLUX_BROADCASTER_VERSION_LABEL}"
                    FLUX_BROADCASTER_SEMANTIC_VERSION)
flux_read_development_version("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt"
                              FLUX_BROADCASTER_DEVELOPMENT_VERSION)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT WIN32)
    message(FATAL_ERROR "Flux Broadcaster targets Windows (DX12) for now")
endif()
if(MSVC)
    add_compile_options(/FS /utf-8)
endif()

# QQuickRhiItem needs Qt 6.7.
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2)
find_package(Qt6 QUIET OPTIONAL_COMPONENTS ShaderTools)
qt_standard_project_setup(REQUIRES 6.7)

# Engine: plain C++, no Qt, so it can run before and without the interface.
add_library(flux-broadcaster-engine STATIC
    src/engine/gpu-adapter-info.cpp
    src/engine/gpu-adapter-info.h
)
target_include_directories(flux-broadcaster-engine PUBLIC src)
target_link_libraries(flux-broadcaster-engine PUBLIC d3d12 dxgi)
target_compile_definitions(flux-broadcaster-engine PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

qt_add_executable(flux-broadcaster WIN32
    src/app/main.cpp
)
target_link_libraries(flux-broadcaster PRIVATE
    flux-broadcaster-engine
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2
    Qt6::GuiPrivate)  # <rhi/qrhi.h> before Qt 6.9 is exported from the private include tree
target_compile_definitions(flux-broadcaster PRIVATE
    FLUX_BROADCASTER_SEMANTIC_VERSION="${FLUX_BROADCASTER_SEMANTIC_VERSION}"
    FLUX_BROADCASTER_DEVELOPMENT_VERSION="${FLUX_BROADCASTER_DEVELOPMENT_VERSION}")
set_target_properties(flux-broadcaster PROPERTIES OUTPUT_NAME "Flux Broadcaster")
# The generated QML type registrations include the headers by file name.
target_include_directories(flux-broadcaster PRIVATE src src/ui)

set(FLUX_BROADCASTER_QML
    qml/Main.qml
    qml/Theme.qml
    qml/FluxIcon.qml
    qml/FluxButton.qml
    qml/Panel.qml
    qml/SelectableRow.qml
    qml/Monitor.qml
    qml/OutputCard.qml
)
# The QML lives in qml/ but belongs to the module's root directory.
foreach(qml_file IN LISTS FLUX_BROADCASTER_QML)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

file(GLOB FLUX_BROADCASTER_ICONS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     CONFIGURE_DEPENDS resources/icons/*.svg)

qt_add_qml_module(flux-broadcaster
    URI Flux.Broadcaster
    VERSION 1.0
    QML_FILES ${FLUX_BROADCASTER_QML}
    SOURCES
        src/ui/gpu-status.cpp
        src/ui/gpu-status.h
        src/ui/video-monitor-item.cpp
        src/ui/video-monitor-item.h
)

qt_add_resources(flux-broadcaster "flux_broadcaster_icons"
    PREFIX "/icons"
    BASE resources/icons
    FILES ${FLUX_BROADCASTER_ICONS})

# Shaders: compiled at build time when Qt Shader Tools is installed, otherwise
# the baked copies next to the sources (made with: qsb --glsl "100 es,120,150"
# --hlsl 50 --msl 12 --qsbversion 65) are used.
if(TARGET Qt6::ShaderTools)
    qt_add_shaders(flux-broadcaster "flux_broadcaster_shaders"
        PREFIX "/"
        FILES shaders/test-pattern.vert shaders/test-pattern.frag)
else()
    qt_add_resources(flux-broadcaster "flux_broadcaster_shaders"
        PREFIX "/"
        FILES shaders/test-pattern.vert.qsb shaders/test-pattern.frag.qsb)
endif()

# Run from the build tree: copy the Qt runtime next to the executable.
find_program(FLUX_WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
option(FLUX_BROADCASTER_DEPLOY_QT "Run windeployqt after each build" ON)
if(FLUX_BROADCASTER_DEPLOY_QT AND FLUX_WINDEPLOYQT)
    add_custom_command(TARGET flux-broadcaster POST_BUILD
        COMMAND "${FLUX_WINDEPLOYQT}" --no-translations --no-system-d3d-compiler
                --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml" "$<TARGET_FILE:flux-broadcaster>"
        COMMENT "Deploying the Qt runtime for Flux Broadcaster"
        VERBATIM)
endif()

include(GNUInstallDirs)
install(TARGETS flux-broadcaster RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
