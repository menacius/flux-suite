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
flux_generate_rc_version_header("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")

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
    src/engine/d3d12/d3d12-context.cpp
    src/engine/d3d12/d3d12-context.h
    src/engine/d3d12/d3d11-bridge.cpp
    src/engine/d3d12/d3d11-bridge.h
    src/engine/render-graph.cpp
    src/engine/render-graph.h
    src/engine/compositor-pipelines.cpp
    src/engine/compositor-pipelines.h
    src/engine/compositor.cpp
    src/engine/compositor.h
    src/engine/scene.h
    src/engine/engine.cpp
    src/engine/engine.h
    src/engine/sources/source.h
    src/engine/sources/generator-sources.cpp
    src/engine/sources/generator-sources.h
    src/engine/sources/graphics-capture-source.cpp
    src/engine/sources/graphics-capture-source.h
    src/engine/sources/camera-source.cpp
    src/engine/sources/camera-source.h
    src/engine/sources/image-source.cpp
    src/engine/sources/image-source.h
    src/engine/sources/title-source.cpp
    src/engine/sources/title-source.h
    src/engine/motion/motion-link.cpp
    src/engine/motion/titles-audio.cpp
    src/engine/motion/motion-link.h
    src/engine/media/media-clock.cpp
    src/engine/media/media-clock.h
    src/engine/media/packet.h
    src/engine/media/video-color.h
    src/engine/media/video-frame-sink.h
    src/engine/media/nvenc-encoder.cpp
    src/engine/media/nvenc-encoder.h
    src/engine/media/audio-input.cpp
    src/engine/media/audio-input.h
    src/engine/media/audio-mixer.cpp
    src/engine/media/audio-mixer.h
    src/engine/media/audio-encoder.cpp
    src/engine/media/audio-encoder.h
    src/engine/media/muxer.cpp
    src/engine/media/muxer.h
    src/engine/media/output-manager.cpp
    src/engine/media/output-manager.h
    src/engine/media/replay-buffer.cpp
    src/engine/media/replay-buffer.h
)
target_include_directories(flux-broadcaster-engine PUBLIC src)

# FFmpeg (muxing, RTMP/SRT/WHIP, AAC, Opus) and the NVENC headers (ffnvcodec),
# from the OBS dependency package (obs-deps, "windows-deps" x64).
# FLUX_BROADCASTER_FFMPEG may name another FFmpeg 8.1 build (include, lib, bin):
# the obs-deps one does TLS with Schannel, which cannot do WHIP's DTLS. The
# build from scripts/build-ffmpeg-openssl.sh uses OpenSSL and carries its
# libraries (OpenSSL, Opus, SRT, zlib) inside the FFmpeg DLLs.
set(FLUX_BROADCASTER_DEPS "" CACHE PATH "obs-deps folder with FFmpeg and ffnvcodec (include, lib, bin)")
set(FLUX_BROADCASTER_FFMPEG "" CACHE PATH "Optional FFmpeg 8.1 build to use instead of the obs-deps one (include, lib, bin)")
set(FLUX_FFMPEG_SEARCH "${FLUX_BROADCASTER_DEPS}")
if(FLUX_BROADCASTER_FFMPEG)
    set(FLUX_FFMPEG_SEARCH "${FLUX_BROADCASTER_FFMPEG}")
endif()
if(NOT "${FLUX_FFMPEG_SEARCH}" STREQUAL "${FLUX_FFMPEG_SEARCH_USED}")
    unset(FLUX_FFMPEG_INCLUDE_DIR CACHE)
    foreach(component avformat avcodec avutil)
        unset(FLUX_${component}_LIBRARY CACHE)
    endforeach()
    set(FLUX_FFMPEG_SEARCH_USED "${FLUX_FFMPEG_SEARCH}" CACHE INTERNAL "")
endif()
find_path(FLUX_FFMPEG_INCLUDE_DIR libavformat/avformat.h PATHS "${FLUX_FFMPEG_SEARCH}/include" NO_DEFAULT_PATH REQUIRED)
find_path(FLUX_NVENC_INCLUDE_DIR ffnvcodec/nvEncodeAPI.h HINTS "${FLUX_BROADCASTER_DEPS}/include" REQUIRED)
foreach(component avformat avcodec avutil)
    find_library(FLUX_${component}_LIBRARY ${component} PATHS "${FLUX_FFMPEG_SEARCH}/lib" NO_DEFAULT_PATH REQUIRED)
endforeach()
target_include_directories(flux-broadcaster-engine SYSTEM PRIVATE "${FLUX_FFMPEG_INCLUDE_DIR}" "${FLUX_NVENC_INCLUDE_DIR}")
target_link_libraries(flux-broadcaster-engine PUBLIC
    "${FLUX_avformat_LIBRARY}" "${FLUX_avcodec_LIBRARY}" "${FLUX_avutil_LIBRARY}")
get_filename_component(FLUX_FFMPEG_LIB_DIR "${FLUX_avformat_LIBRARY}" DIRECTORY)
get_filename_component(FLUX_FFMPEG_ROOT "${FLUX_FFMPEG_LIB_DIR}" DIRECTORY)
set(FLUX_FFMPEG_BIN_DIR "${FLUX_FFMPEG_ROOT}/bin")
target_link_libraries(flux-broadcaster-engine PUBLIC
    d3d12 dxgi d3d11 dxguid windowsapp
    mfplat mfreadwrite mf mfuuid windowscodecs dwmapi avrt ole32)
target_compile_definitions(flux-broadcaster-engine PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(flux-broadcaster-engine PRIVATE /bigobj /W4 /wd4100)
endif()

# Compositor shaders: HLSL compiled by fxc (Windows SDK) into headers with
# the bytecode, one per entry point.
find_program(FLUX_FXC fxc
    HINTS "$ENV{WindowsSdkVerBinPath}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
    REQUIRED)
set(FLUX_BROADCASTER_HLSL "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/shaders/compositor.hlsl")
set(FLUX_BROADCASTER_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
set(FLUX_BROADCASTER_SHADER_HEADERS)
foreach(entry vs_quad ps_rgba ps_rgba_premultiplied ps_rgbx ps_scrgb ps_nv12 ps_test_pattern ps_copy ps_crossfade ps_monitor ps_luma ps_chroma)
    if(entry MATCHES "^vs_")
        set(profile vs_5_1)
    else()
        set(profile ps_5_1)
    endif()
    set(header "${FLUX_BROADCASTER_SHADER_DIR}/compositor_${entry}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FLUX_BROADCASTER_SHADER_DIR}"
        COMMAND "${FLUX_FXC}" /nologo /T ${profile} /E ${entry} /O3 /WX /Vn g_${entry}
                /Fh "${header}" "${FLUX_BROADCASTER_HLSL}"
        DEPENDS "${FLUX_BROADCASTER_HLSL}"
        COMMENT "fxc ${entry}"
        VERBATIM)
    list(APPEND FLUX_BROADCASTER_SHADER_HEADERS "${header}")
endforeach()
target_sources(flux-broadcaster-engine PRIVATE ${FLUX_BROADCASTER_SHADER_HEADERS})
target_include_directories(flux-broadcaster-engine PRIVATE "${FLUX_BROADCASTER_SHADER_DIR}")

qt_add_executable(flux-broadcaster WIN32
    src/app/main.cpp
    resources/flux-broadcaster.rc   # exe icon and version information
)
target_link_libraries(flux-broadcaster PRIVATE
    flux-broadcaster-engine
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2
    Qt6::GuiPrivate   # <rhi/qrhi.h> before Qt 6.9 is exported from the private include tree
    crypt32)          # DPAPI for the stream key
target_compile_definitions(flux-broadcaster PRIVATE
    FLUX_BROADCASTER_SEMANTIC_VERSION="${FLUX_BROADCASTER_SEMANTIC_VERSION}"
    FLUX_BROADCASTER_DEVELOPMENT_VERSION="${FLUX_BROADCASTER_DEVELOPMENT_VERSION}")
set_target_properties(flux-broadcaster PROPERTIES OUTPUT_NAME "Flux Broadcaster")
# The generated QML type registrations include the headers by file name.
target_include_directories(flux-broadcaster PRIVATE src src/ui "${CMAKE_CURRENT_BINARY_DIR}/generated")

set(FLUX_BROADCASTER_QML
    qml/Main.qml
    qml/Theme.qml
    qml/FluxIcon.qml
    qml/FluxButton.qml
    qml/Panel.qml
    qml/SelectableRow.qml
    qml/Monitor.qml
    qml/OutputCard.qml
    qml/IconToggle.qml
    qml/NumberField.qml
    qml/AddSourcePopup.qml
    qml/AudioStrip.qml
    qml/AddAudioPopup.qml
    qml/OutputSettingsPopup.qml
    qml/TitlesDock.qml
    qml/CommandPalette.qml
    qml/DockManager.qml
    qml/DockArea.qml
    qml/DockMenu.qml
    qml/LayoutMenu.qml
    qml/HotkeysDialog.qml
    qml/TabGroup.qml
    qml/ScenesDock.qml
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
        src/ui/output-controller.cpp
        src/ui/output-controller.h
        src/ui/engine-controller.cpp
        src/ui/engine-controller.h
        src/ui/layout-store.cpp
        src/ui/layout-store.h
        src/ui/video-monitor-item.cpp
        src/ui/video-monitor-item.h
)

qt_add_resources(flux-broadcaster "flux_broadcaster_icons"
    PREFIX "/icons"
    BASE resources/icons
    FILES ${FLUX_BROADCASTER_ICONS})
# The app icon (window, taskbar, header): the Flux Suite icon in the
# Broadcaster's orange, from apps/flux-suite-installer/tools/generate_brand_icons.py.
qt_add_resources(flux-broadcaster "flux_broadcaster_app_icon"
    PREFIX "/"
    BASE resources
    FILES resources/flux-broadcaster-icon.svg)

# Shaders: compiled at build time when Qt Shader Tools is installed, otherwise
# the baked copies next to the sources (made with: qsb --glsl "100 es,120,150"
# --hlsl 50 --msl 12 --qsbversion 65) are used.
if(TARGET Qt6::ShaderTools)
    qt_add_shaders(flux-broadcaster "flux_broadcaster_shaders"
        PREFIX "/"
        FILES shaders/monitor.vert shaders/monitor.frag)
else()
    qt_add_resources(flux-broadcaster "flux_broadcaster_shaders"
        PREFIX "/"
        FILES shaders/monitor.vert.qsb shaders/monitor.frag.qsb)
endif()

# Run from the build tree: copy the Qt runtime next to the executable.
# FFmpeg's DLLs and what they load, next to the executable.
if(FLUX_BROADCASTER_FFMPEG)
    set(FLUX_FFMPEG_RUNTIME avformat-62 avcodec-62 avutil-60 swresample-6)
else()
    set(FLUX_FFMPEG_RUNTIME avformat-62 avcodec-62 avutil-60 swresample-6 zlib librist srt libx264-164)
endif()
foreach(dll IN LISTS FLUX_FFMPEG_RUNTIME)
    add_custom_command(TARGET flux-broadcaster POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FLUX_FFMPEG_BIN_DIR}/${dll}.dll" "$<TARGET_FILE_DIR:flux-broadcaster>"
        VERBATIM)
endforeach()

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
