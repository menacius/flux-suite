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
flux_read_optional_development_version("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt"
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
find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets Svg LinguistTools)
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
    src/engine/video-effects.cpp
    src/engine/video-effects.h
    src/engine/scene.h
    src/engine/luma-wipes.cpp
    src/engine/luma-wipes.h
    src/engine/transition-table.h
    src/engine/wipe-patterns.h
    src/engine/projector-timers.h
    src/engine/teleprompter.h
    src/engine/engine.cpp
    src/engine/engine.h
    src/engine/sources/source.h
    src/engine/sources/generator-sources.cpp
    src/engine/sources/generator-sources.h
    src/engine/sources/graphics-capture-source.cpp
    src/engine/sources/graphics-capture-source.h
    src/engine/sources/camera-source.cpp
    src/engine/sources/camera-source.h
    src/engine/sources/directshow-camera.cpp
    src/engine/sources/directshow-camera.h
    src/engine/sources/image-source.cpp
    src/engine/sources/slideshow-source.cpp
    src/engine/sources/image-source.h
    src/engine/sources/title-source.cpp
    src/engine/sources/title-source.h
    src/engine/sources/camera-play.h
    src/engine/sources/virtual-set-source.cpp
    src/engine/sources/virtual-set-source.h
    src/engine/sources/audio-source.cpp
    src/engine/sources/audio-source.h
    src/engine/sources/queued-video-source.cpp
    src/engine/sources/queued-video-source.h
    src/engine/sources/media-source.cpp
    src/engine/sources/media-source.h
    src/engine/sources/subtitles.cpp
    src/engine/sources/subtitle-embedded.cpp
    src/engine/sources/subtitle-embedded.h
    src/engine/sources/subtitles.h
    src/engine/sources/subtitle-overlay.cpp
    src/engine/sources/subtitle-overlay.h
    src/engine/sources/ndi-source.cpp
    src/engine/sources/ndi-source.h
    src/engine/sources/browser-source.cpp
    src/engine/sources/browser-source.h
    src/engine/sources/whip-server.cpp
    src/engine/sources/whip-server.h
    src/engine/sources/whip-source.cpp
    src/engine/sources/whip-source.h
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
    src/engine/media/video-encoder.cpp
    src/engine/media/video-encoder.h
    src/engine/media/frame-readback.cpp
    src/engine/media/frame-readback.h
    src/engine/media/readback-encoder.cpp
    src/engine/media/readback-encoder.h
    src/engine/sources/game-capture-protocol.h
    src/engine/sources/game-capture-source.cpp
    src/engine/sources/game-capture-source.h
    src/engine/media/virtual-camera.cpp
    src/engine/media/virtual-camera.h
    src/virtual-camera/vcam-shared.h
    src/engine/media/mf-encoder.cpp
    src/engine/media/mf-encoder.h
    src/engine/media/x264-encoder.cpp
    src/engine/media/x264-encoder.h
    src/engine/media/audio-input.cpp
    src/engine/media/audio-input.h
    src/engine/media/asio-driver.h
    src/engine/media/asio-input.cpp
    src/engine/media/asio-input.h
    src/engine/media/audio-mixer.cpp
    src/engine/media/audio-filters.cpp
    src/engine/media/nvidia-afx.cpp
    src/engine/nvidia-vfx.cpp
    src/engine/media/audio-filters.h
    src/engine/media/time-stretch.cpp
    src/engine/media/time-stretch.h
    src/engine/media/vst3-host.cpp
    src/engine/media/vst3-host.h
    src/engine/media/loudness-meter.cpp
    src/engine/media/loudness-meter.h
    src/engine/media/audio-monitor.cpp
    src/engine/media/audio-mixer.h
    src/engine/media/audio-monitor.h
    src/engine/media/audio-encoder.cpp
    src/engine/media/audio-encoder.h
    src/engine/media/muxer.cpp
    src/engine/media/muxer.h
    src/engine/media/connection-quality.h
    src/engine/media/encoding-profiles.cpp
    src/engine/media/encoding-profiles.h
    src/engine/media/output-manager.cpp
    src/engine/media/output-manager.h
    src/engine/media/replay-buffer.cpp
    src/engine/media/replay-buffer.h
    src/engine/media/remux.cpp
    src/engine/media/remux.h
    src/engine/plugins/plugin-manager.cpp
    src/engine/plugins/plugin-manager.h
    src/engine/plugins/video-filters.cpp
    src/engine/plugins/video-filters.h
    sdk/include/flux-broadcaster-plugin.h
)
target_include_directories(flux-broadcaster-engine PUBLIC src sdk/include)

# Flux Render: the ray traced 3D of the Virtual Set source (shaders need dxc,
# from the Windows SDK).
add_subdirectory("${FLUX_REPOSITORY_ROOT}/packages/flux-render" flux-render)
target_link_libraries(flux-broadcaster-engine PUBLIC flux-render)

# The Luma Wipe's images (OBS Studio's luma_wipes), built into the engine.
file(GLOB FLUX_LUMA_WIPE_IMAGES CONFIGURE_DEPENDS resources/luma_wipes/*.png)
set(FLUX_LUMA_WIPES_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/generated/luma-wipe-images.cpp")
add_custom_command(OUTPUT "${FLUX_LUMA_WIPES_SOURCE}"
    COMMAND "${CMAKE_COMMAND}" "-DDIR=${CMAKE_CURRENT_SOURCE_DIR}/resources/luma_wipes"
            "-DOUT=${FLUX_LUMA_WIPES_SOURCE}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-luma-wipes.cmake"
    DEPENDS ${FLUX_LUMA_WIPE_IMAGES} cmake/embed-luma-wipes.cmake
    COMMENT "Embedding the luma wipe images"
    VERBATIM)
target_sources(flux-broadcaster-engine PRIVATE "${FLUX_LUMA_WIPES_SOURCE}")
target_compile_definitions(flux-broadcaster-engine PRIVATE
    FLUX_BROADCASTER_SEMANTIC_VERSION="${FLUX_BROADCASTER_SEMANTIC_VERSION}")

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
    foreach(component avformat avcodec avutil swscale swresample)
        unset(FLUX_${component}_LIBRARY CACHE)
    endforeach()
    set(FLUX_FFMPEG_SEARCH_USED "${FLUX_FFMPEG_SEARCH}" CACHE INTERNAL "")
endif()
find_path(FLUX_FFMPEG_INCLUDE_DIR libavformat/avformat.h PATHS "${FLUX_FFMPEG_SEARCH}/include" NO_DEFAULT_PATH REQUIRED)
find_path(FLUX_NVENC_INCLUDE_DIR ffnvcodec/nvEncodeAPI.h HINTS "${FLUX_BROADCASTER_DEPS}/include" REQUIRED)
foreach(component avformat avcodec avutil swscale swresample)
    find_library(FLUX_${component}_LIBRARY ${component} PATHS "${FLUX_FFMPEG_SEARCH}/lib" NO_DEFAULT_PATH REQUIRED)
endforeach()
target_include_directories(flux-broadcaster-engine SYSTEM PRIVATE "${FLUX_FFMPEG_INCLUDE_DIR}" "${FLUX_NVENC_INCLUDE_DIR}")
# Noise suppression: RNNoise and SpeexDSP, static, from obs-deps.
find_library(FLUX_RNNOISE_LIBRARY rnnoise PATHS "${FLUX_BROADCASTER_DEPS}/lib" NO_DEFAULT_PATH REQUIRED)
find_library(FLUX_SPEEXDSP_LIBRARY speexdsp PATHS "${FLUX_BROADCASTER_DEPS}/lib" NO_DEFAULT_PATH REQUIRED)
# Only the filters see obs-deps' include folder: it has another FFmpeg's headers.
# VST3 effects: Steinberg's SDK (MIT), its three repositories base,
# pluginterfaces and public.sdk in one folder. Without it, no VST3.
set(FLUX_VST3_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../../Deps/vst3sdk" CACHE PATH "VST3 SDK folder")
if(EXISTS "${FLUX_VST3_SDK}/pluginterfaces/base/funknown.h")
    set(vst3 "${FLUX_VST3_SDK}")
    add_library(flux-vst3sdk STATIC
        "${vst3}/base/source/fbuffer.cpp"
        "${vst3}/base/source/fdebug.cpp"
        "${vst3}/base/source/fobject.cpp"
        "${vst3}/base/source/fstring.cpp"
        "${vst3}/base/source/updatehandler.cpp"
        "${vst3}/base/thread/source/flock.cpp"
        "${vst3}/pluginterfaces/base/conststringtable.cpp"
        "${vst3}/pluginterfaces/base/coreiids.cpp"
        "${vst3}/pluginterfaces/base/funknown.cpp"
        "${vst3}/pluginterfaces/base/ustring.cpp"
        "${vst3}/public.sdk/source/common/commoniids.cpp"
        "${vst3}/public.sdk/source/common/commonstringconvert.cpp"
        "${vst3}/public.sdk/source/common/memorystream.cpp"
        "${vst3}/public.sdk/source/common/threadchecker_win32.cpp"
        "${vst3}/public.sdk/source/vst/vstinitiids.cpp"
        "${vst3}/public.sdk/source/vst/utility/stringconvert.cpp"
        "${vst3}/public.sdk/source/vst/hosting/connectionproxy.cpp"
        "${vst3}/public.sdk/source/vst/hosting/hostclasses.cpp"
        "${vst3}/public.sdk/source/vst/hosting/module.cpp"
        "${vst3}/public.sdk/source/vst/hosting/module_win32.cpp"
        "${vst3}/public.sdk/source/vst/hosting/parameterchanges.cpp"
        "${vst3}/public.sdk/source/vst/hosting/pluginterfacesupport.cpp"
        "${vst3}/public.sdk/source/vst/hosting/plugprovider.cpp")
    target_include_directories(flux-vst3sdk SYSTEM PUBLIC "${vst3}")
    target_compile_definitions(flux-vst3sdk PUBLIC "$<$<CONFIG:Debug>:DEVELOPMENT=1>"
                                                   "$<$<NOT:$<CONFIG:Debug>>:RELEASE=1>" PRIVATE UNICODE _UNICODE)
    target_compile_options(flux-vst3sdk PRIVATE /w)
    # The SDK's paths are C++17's: C++20 changed u8string().
    set_target_properties(flux-vst3sdk PROPERTIES CXX_STANDARD 17)
    target_link_libraries(flux-broadcaster-engine PRIVATE flux-vst3sdk)
    target_compile_definitions(flux-broadcaster-engine PRIVATE FLUX_HAVE_VST3)
else()
    message(STATUS "VST3 SDK not found in ${FLUX_VST3_SDK}: built without VST3")
endif()

set_source_files_properties(src/engine/media/audio-filters.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${FLUX_BROADCASTER_DEPS}/include")
target_link_libraries(flux-broadcaster-engine PUBLIC "${FLUX_RNNOISE_LIBRARY}" "${FLUX_SPEEXDSP_LIBRARY}")
target_link_libraries(flux-broadcaster-engine PUBLIC
    "${FLUX_avformat_LIBRARY}" "${FLUX_avcodec_LIBRARY}" "${FLUX_avutil_LIBRARY}"
    "${FLUX_swscale_LIBRARY}" "${FLUX_swresample_LIBRARY}")
# x264: the software H.264 encoder (GPL), from obs-deps. Its header is in
# obs-deps' include folder, which only the files that need it see.
find_library(FLUX_X264_LIBRARY libx264 PATHS "${FLUX_BROADCASTER_DEPS}/lib" NO_DEFAULT_PATH REQUIRED)
set_source_files_properties(src/engine/media/x264-encoder.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${FLUX_BROADCASTER_DEPS}/include")
target_link_libraries(flux-broadcaster-engine PUBLIC "${FLUX_X264_LIBRARY}" mfplat mfuuid mf)
# WHIP input: libdatachannel (WebRTC), from obs-deps.
find_library(FLUX_DATACHANNEL_LIBRARY datachannel PATHS "${FLUX_BROADCASTER_DEPS}/lib" NO_DEFAULT_PATH REQUIRED)
set_source_files_properties(src/engine/sources/whip-server.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${FLUX_BROADCASTER_DEPS}/include")
target_link_libraries(flux-broadcaster-engine PUBLIC "${FLUX_DATACHANNEL_LIBRARY}" ws2_32 iphlpapi)
# Browser source: the WebView2 SDK (NuGet Microsoft.Web.WebView2). Its loader is
# linked in; the runtime is part of Windows 11.
file(GLOB FLUX_WEBVIEW2_PACKAGES LIST_DIRECTORIES true
     "$ENV{USERPROFILE}/.nuget/packages/microsoft.web.webview2/*")
list(SORT FLUX_WEBVIEW2_PACKAGES COMPARE NATURAL ORDER DESCENDING)
set(FLUX_WEBVIEW2_ROOT "" CACHE PATH "Microsoft.Web.WebView2 NuGet package folder (has build/native)")
find_path(FLUX_WEBVIEW2_INCLUDE_DIR WebView2.h
    PATHS "${FLUX_WEBVIEW2_ROOT}" ${FLUX_WEBVIEW2_PACKAGES}
    PATH_SUFFIXES build/native/include NO_DEFAULT_PATH REQUIRED)
find_library(FLUX_WEBVIEW2_LIBRARY WebView2LoaderStatic
    PATHS "${FLUX_WEBVIEW2_INCLUDE_DIR}/../x64" NO_DEFAULT_PATH REQUIRED)
target_include_directories(flux-broadcaster-engine SYSTEM PRIVATE "${FLUX_WEBVIEW2_INCLUDE_DIR}")
target_link_libraries(flux-broadcaster-engine PUBLIC "${FLUX_WEBVIEW2_LIBRARY}" CoreMessaging version shlwapi)
# NDI 6 SDK headers (the runtime is loaded when an NDI source opens).
find_path(FLUX_NDI_INCLUDE_DIR Processing.NDI.Lib.h
    PATHS "$ENV{NDI_SDK_DIR}/Include" "C:/Program Files/NDI/NDI 6 SDK/Include" NO_DEFAULT_PATH REQUIRED)
target_include_directories(flux-broadcaster-engine SYSTEM PRIVATE "${FLUX_NDI_INCLUDE_DIR}")
get_filename_component(FLUX_FFMPEG_LIB_DIR "${FLUX_avformat_LIBRARY}" DIRECTORY)
get_filename_component(FLUX_FFMPEG_ROOT "${FLUX_FFMPEG_LIB_DIR}" DIRECTORY)
set(FLUX_FFMPEG_BIN_DIR "${FLUX_FFMPEG_ROOT}/bin")
target_link_libraries(flux-broadcaster-engine PUBLIC
    d3d12 dxgi d3d11 d3dcompiler dxguid windowsapp
    mfplat mfreadwrite mf mfuuid windowscodecs d2d1 dwrite dwmapi avrt ole32 oleaut32 strmiids mmdevapi cfgmgr32)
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
foreach(entry vs_quad ps_rgba ps_rgba_premultiplied ps_rgbx ps_scrgb ps_nv12 ps_uyvy ps_linear ps_zero ps_unpremultiply ps_filter ps_test_pattern ps_copy ps_downscale ps_crossfade ps_monitor ps_monitor_alpha ps_scene_feed ps_luma ps_chroma ps_fsr_easu ps_fsr_rcas ps_resample)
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
set(FLUX_BROADCASTER_EFFECTS_HLSL "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/shaders/effects.hlsl")
foreach(entry vs_full ps_premultiply ps_down ps_blur ps_kawase_down ps_kawase_up ps_motion ps_blur_composite ps_shape_mask ps_inset ps_window ps_sdf_seed ps_sdf_flood ps_sdf_distance ps_sdf_composite ps_color_grade ps_transform ps_stylize)
    if(entry MATCHES "^vs_")
        set(profile vs_5_1)
    else()
        set(profile ps_5_1)
    endif()
    set(header "${FLUX_BROADCASTER_SHADER_DIR}/effects_${entry}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FLUX_BROADCASTER_SHADER_DIR}"
        COMMAND "${FLUX_FXC}" /nologo /T ${profile} /E ${entry} /O3 /WX /Vn g_${entry}
                /Fh "${header}" "${FLUX_BROADCASTER_EFFECTS_HLSL}"
        DEPENDS "${FLUX_BROADCASTER_EFFECTS_HLSL}"
        COMMENT "fxc effects ${entry}"
        VERBATIM)
    list(APPEND FLUX_BROADCASTER_SHADER_HEADERS "${header}")
endforeach()
target_sources(flux-broadcaster-engine PRIVATE ${FLUX_BROADCASTER_SHADER_HEADERS})
target_include_directories(flux-broadcaster-engine PRIVATE "${FLUX_BROADCASTER_SHADER_DIR}")

# Tests of the engine parts that need no GPU (ctest -C RelWithDebInfo).
enable_testing()
# The virtual camera: a DirectShow filter other programs load, so its C++
# runtime is linked in.
add_library(flux-virtualcam MODULE
    src/virtual-camera/vcam-filter.cpp
    src/virtual-camera/vcam-filter.def
    src/virtual-camera/vcam-shared.h)
set_target_properties(flux-virtualcam PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(flux-virtualcam PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(flux-virtualcam PRIVATE strmiids ole32 oleaut32 uuid advapi32)

add_executable(flux-broadcaster-tests tests/engine-tests.cpp)
target_link_libraries(flux-broadcaster-tests PRIVATE flux-broadcaster-engine)
target_include_directories(flux-broadcaster-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
add_test(NAME flux-broadcaster-engine COMMAND flux-broadcaster-tests)

# The plugin SDK's example (sdk/examples), in C. Built beside the program,
# not into its plugins folder: the tests load it from where it is built.
enable_language(C)
add_library(flux-broadcaster-example-plugin MODULE sdk/examples/example-plugin.c)
target_include_directories(flux-broadcaster-example-plugin PRIVATE sdk/include)
set_target_properties(flux-broadcaster-example-plugin PROPERTIES
    OUTPUT_NAME "flux-example-plugin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk-examples")
add_dependencies(flux-broadcaster-tests flux-broadcaster-example-plugin)
target_compile_definitions(flux-broadcaster-tests PRIVATE
    FLUX_TEST_PLUGIN_DIR="$<TARGET_FILE_DIR:flux-broadcaster-example-plugin>")
# A test NDI sender ("Flux Test": a flash and a beep every second).
# "Import from OBS" on its own: converts an OBS folder into a data folder
# given on the command line (not a test ctest runs: it needs an OBS install).
add_executable(flux-broadcaster-obs-import-test EXCLUDE_FROM_ALL
    tests/obs-import-test.cpp src/ui/obs-convert.cpp src/ui/title-store.cpp)
target_include_directories(flux-broadcaster-obs-import-test PRIVATE src/ui)
target_link_libraries(flux-broadcaster-obs-import-test PRIVATE Qt6::Core Qt6::Gui)

add_executable(flux-broadcaster-ndi-send tests/ndi-send.cpp)
target_include_directories(flux-broadcaster-ndi-send SYSTEM PRIVATE "${FLUX_NDI_INCLUDE_DIR}")

# The browser docks' page (ui/web-dock-item.cpp).
set_source_files_properties(src/ui/web-dock-item.cpp PROPERTIES INCLUDE_DIRECTORIES "${FLUX_WEBVIEW2_INCLUDE_DIR}")
qt_add_executable(flux-broadcaster WIN32
    src/app/main.cpp
    resources/flux-broadcaster.rc   # exe icon and version information
)
target_link_libraries(flux-broadcaster PRIVATE
    flux-broadcaster-engine
    Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2
    Qt6::Widgets Qt6::Svg   # the Flux Suite splash card (flux-brand-card.h)
    Qt6::GuiPrivate   # <rhi/qrhi.h> before Qt 6.9 is exported from the private include tree
    crypt32           # DPAPI for the stream key
    bcrypt            # the signature of the online list
    Qt6::CorePrivate) # QZipReader, for downloaded packages
target_compile_definitions(flux-broadcaster PRIVATE
    FLUX_BROADCASTER_SEMANTIC_VERSION="${FLUX_BROADCASTER_SEMANTIC_VERSION}"
    FLUX_BROADCASTER_DEVELOPMENT_VERSION="${FLUX_BROADCASTER_DEVELOPMENT_VERSION}")
set_target_properties(flux-broadcaster PROPERTIES OUTPUT_NAME "Flux Broadcaster")
# The generated QML type registrations include the headers by file name.
target_include_directories(flux-broadcaster PRIVATE src src/ui src/remote "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${FLUX_SUITE_COMMON_DIR}/Shared")

set(FLUX_BROADCASTER_QML
    qml/Main.qml
    qml/Theme.qml
    qml/BlendModes.qml
    qml/BoundsTypes.qml
    qml/FluxIcon.qml
    qml/FluxButton.qml
    qml/Panel.qml
    qml/SelectableRow.qml
    qml/Monitor.qml
    qml/OutputCard.qml
    qml/IconToggle.qml
    qml/NumberField.qml
    qml/AddSourceWindow.qml
    qml/WindowFooter.qml
    qml/AudioStrip.qml
    qml/MonitorDevices.qml
    qml/FiltersView.qml
    qml/FilterList.qml
    qml/FilterParams.qml
    qml/FilterPicker.qml
    qml/SettingRow.qml
    qml/SettingChoice.qml
    qml/FluxColorPicker.qml
    qml/FluxColorPopup.qml
    qml/FluxSlider.qml
    qml/FluxRangeSlider.qml
    qml/OutputSettingsPopup.qml
    qml/EncodingProfilesWindow.qml
    qml/SpeedTestWindow.qml
    qml/GraphicsDock.qml
    qml/KeyerDock.qml
    qml/MediaControlsDock.qml
    qml/MediaPlaylist.qml
    qml/MediaSectionWindow.qml
    qml/MediaTime.qml
    qml/CameraControls.qml
    qml/CamerasMasksDock.qml
    qml/TitleOptions.qml
    qml/MaskPad.qml
    qml/CommandPalette.qml
    qml/DockManager.qml
    qml/DockBadge.qml
    qml/DockArea.qml
    qml/PairHandle.qml
    qml/LayoutMenu.qml
    qml/HotkeyActions.qml
    qml/HotkeySettings.qml
    qml/TabGroup.qml
    qml/ScenesDock.qml
    qml/WorkspaceMenu.qml
    qml/ObsImportWindow.qml
    qml/WizardWindow.qml
    qml/WizardHeading.qml
    qml/WizardChoices.qml
    qml/WizardSummary.qml
    qml/WizardNamePage.qml
    qml/WizardVideoPage.qml
    qml/WizardStreamPage.qml
    qml/WizardRecordingPage.qml
    qml/WizardSoundPage.qml
    qml/WizardScenesPage.qml
    qml/SetupWizard.qml
    qml/CollectionWizard.qml
    qml/ProfileWizard.qml
    qml/MonitorPopup.qml
    qml/SettingsDialog.qml
    qml/PluginSettingsPage.qml
    qml/PluginSettingsView.qml
    qml/PluginDock.qml
    qml/WebDock.qml
    qml/WebDocksWindow.qml
    qml/InteractWindow.qml
    qml/MissingFilesWindow.qml
    qml/FluxWindow.qml
    qml/DockStack.qml
        qml/DockWindow.qml
    qml/FluxSwitch.qml
    qml/SourceSettingsWindow.qml
    qml/SceneSettingsWindow.qml
    qml/GroupSettingsWindow.qml
    qml/MasterFiltersWindow.qml
    qml/GuidesOverlay.qml
    qml/ScreenPickerOverlay.qml
    qml/GuideCatalog.qml
    qml/GuidesSettings.qml
    qml/FormCheck.qml
    qml/FormChoice.qml
    qml/FormField.qml
    qml/FormHeading.qml
    qml/FormHint.qml
    qml/FormDial.qml
    qml/FormLabel.qml
    qml/FormNumberBox.qml
    qml/ContentList.qml
    qml/Accounts.qml
    qml/AccountsView.qml
    qml/AccountSignInWindow.qml
    qml/BroadcastDock.qml
    qml/Relief.qml
    qml/FormTabs.qml
    qml/FormTableRow.qml
    qml/GraphicsCalls.qml
    qml/DataSourcesWindow.qml
    qml/TableMappingWindow.qml
    qml/VariablesWindow.qml
    qml/ViewButton.qml
    qml/ProgressLine.qml
    qml/ActivityPopup.qml
    qml/ActivityStatus.qml
    qml/TemplateLibraryWindow.qml
    qml/Sparkline.qml
    qml/StatTile.qml
    qml/SignalBars.qml
    qml/SignalIcon.qml
    qml/ColourMenu.qml
    qml/PerformanceView.qml
    qml/ProjectorWindow.qml
    qml/ProjectorManager.qml
    qml/MultiviewView.qml
    qml/MultiviewSettings.qml
    qml/SceneSwitcherWindow.qml
    qml/Screens.qml
    qml/ScreenSettings.qml
    qml/TimersSettings.qml
    qml/SubtitleOptions.qml
    qml/TimersOverlay.qml
    qml/PrompterView.qml
    qml/TeleprompterWindow.qml
    qml/TeleprompterDock.qml
    qml/TeleprompterSettings.qml
    qml/SourcesDock.qml
    qml/PreviewEditor.qml
    qml/PreviewLoading.qml
    qml/StudioControls.qml
    qml/TransitionsDock.qml
    qml/TransitionSettingsWindow.qml
    qml/TransitionTableWindow.qml
    qml/FluxMenu.qml
    qml/FluxMenuItem.qml
    qml/FluxMenuSeparator.qml
    qml/FluxDialog.qml
)
# The QML lives in qml/ but belongs to the module's root directory.
foreach(qml_file IN LISTS FLUX_BROADCASTER_QML)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/Theme.qml qml/Screens.qml qml/BlendModes.qml qml/BoundsTypes.qml qml/MediaTime.qml qml/Accounts.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

file(GLOB FLUX_BROADCASTER_ICONS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
     CONFIGURE_DEPENDS resources/icons/*.svg)

qt_add_qml_module(flux-broadcaster
    URI Flux.Broadcaster
    VERSION 1.0
    QML_FILES ${FLUX_BROADCASTER_QML}
    SOURCES
        src/ui/gpu-status.cpp
        src/ui/transition-preview.cpp
        src/ui/transition-preview.h
        src/engine/wipe-patterns.h
        src/ui/gpu-status.h
        src/ui/performance-monitor.cpp
        src/ui/performance-monitor.h
        src/ui/sparkline-graph.cpp
        src/ui/sparkline-graph.h
        src/ui/filter-catalog.cpp
        src/ui/filter-catalog.h
        src/ui/file-name.cpp
        src/ui/file-name.h
        src/ui/vst3-catalog.cpp
        src/ui/vst3-catalog.h
        src/ui/output-controller.cpp
        src/ui/output-controller.h
        src/ui/encoding-profile-store.cpp
        src/ui/encoding-profile-store.h
        src/ui/speed-test.cpp
        src/ui/speed-test.h
        src/ui/engine-controller.cpp
        src/ui/engine-controller-keys.cpp
        src/ui/engine-controller-sources.cpp
        src/ui/engine-controller-transitions.cpp
        src/ui/engine-controller-titles.cpp
        src/ui/engine-controller-cameras.cpp
        src/ui/engine-controller.h
        src/ui/hotkeys.cpp
        src/ui/hotkeys.h
        src/ui/layout-store.cpp
        src/ui/layout-store.h
        src/ui/app-settings.cpp
        src/ui/app-settings.h
        src/ui/language.cpp
        src/ui/language.h
        src/ui/plugin-bridge.cpp
        src/ui/plugin-bridge.h
        src/ui/content-store.cpp
        src/ui/content-store.h
        src/ui/account-link.cpp
        src/ui/account-link.h
        src/ui/theme-manager.cpp
        src/ui/theme-manager.h
        src/ui/screen-picker.cpp
        src/ui/screen-picker.h
        src/ui/workspace.cpp
        src/ui/workspace.h
        src/ui/title-store.cpp
        src/ui/title-store.h
        src/ui/obs-convert.cpp
        src/ui/obs-convert.h
        src/ui/obs-importer.cpp
        src/ui/obs-importer.h
        src/ui/projector-timers-controller.cpp
        src/ui/projector-timers-controller.h
        src/ui/scene-switcher.cpp
        src/ui/scene-switcher.h
        src/ui/teleprompter-controller.cpp
        src/ui/teleprompter-controller.h
        src/remote/teleprompter-remote.cpp
        src/remote/teleprompter-remote.h
        src/ui/video-monitor-item.cpp
        src/ui/video-monitor-item.h
        src/ui/picture-item.cpp
        src/ui/picture-item.h
        src/ui/web-dock-item.cpp
        src/ui/web-dock-item.h
        src/ui/source-preview-item.cpp
        src/ui/source-preview-item.h
        src/ui/template-preview-item.cpp
        src/ui/template-preview-item.h
        src/remote/websocket-server.cpp
        src/remote/websocket-server.h
        src/remote/remote-server.cpp
        src/remote/remote-server.h
)

# The translations (ui/language.h): each i18n/*.ts becomes a .qm in the
# resources. "cmake --build <dir> --target update_translations" brings the .ts
# files up to the sources. (Not qt_add_translations: in 6.8 it breaks on a
# source path with spaces.)
set(FLUX_BROADCASTER_QM)
foreach(language IN ITEMS el)
    set(ts "${CMAKE_CURRENT_SOURCE_DIR}/i18n/flux-broadcaster_${language}.ts")
    set(qm "${CMAKE_CURRENT_BINARY_DIR}/i18n/flux-broadcaster_${language}.qm")
    add_custom_command(OUTPUT "${qm}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/i18n"
        COMMAND Qt6::lrelease "${ts}" -qm "${qm}"
        DEPENDS "${ts}"
        VERBATIM)
    set_source_files_properties("${qm}" PROPERTIES QT_RESOURCE_ALIAS "flux-broadcaster_${language}.qm")
    list(APPEND FLUX_BROADCASTER_QM "${qm}")
endforeach()
qt_add_resources(flux-broadcaster "flux_broadcaster_translations"
    PREFIX "/i18n"
    FILES ${FLUX_BROADCASTER_QM})
add_custom_target(update_translations
    COMMAND Qt6::lupdate qml src -extensions qml,cpp,h -locations relative
        -ts i18n/flux-broadcaster_el.ts
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    VERBATIM)

# For this computer's build only: package-windows.ps1 leaves it out.
flux_render_add_reconstruction(flux-broadcaster)

qt_add_resources(flux-broadcaster "flux_broadcaster_icons"
    PREFIX "/icons"
    BASE resources/icons
    FILES ${FLUX_BROADCASTER_ICONS})
# What each camera of a built-in set shows: flux-render-preview's pictures of
# the presets, 256x144.
file(GLOB FLUX_BROADCASTER_SET_PICTURES CONFIGURE_DEPENDS resources/virtual-sets/*.jpg)
qt_add_resources(flux-broadcaster "flux_broadcaster_set_pictures"
    PREFIX "/virtual-sets"
    BASE resources/virtual-sets
    FILES ${FLUX_BROADCASTER_SET_PICTURES})
# The built-in themes (ThemeManager); the user's own are in <data>/themes.
qt_add_resources(flux-broadcaster "flux_broadcaster_themes"
    PREFIX "/themes"
    BASE resources/themes
    FILES resources/themes/dark.json resources/themes/light.json)
# The key the online list of themes and plugins is signed with: the update
# feed's (ui/content-store.h).
qt_add_resources(flux-broadcaster "flux_broadcaster_content_key"
    PREFIX "/content"
    BASE ../flux-suite-installer/resources
    FILES ../flux-suite-installer/resources/update-public-key.json)
# The app icon (window, taskbar, header): the Flux Suite icon in the
# Broadcaster's blue, from apps/flux-suite-installer/tools/generate_brand_icons.py.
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
        FILES shaders/monitor.vert shaders/monitor.frag shaders/icon.frag)
else()
    qt_add_resources(flux-broadcaster "flux_broadcaster_shaders"
        PREFIX "/"
        FILES shaders/monitor.vert.qsb shaders/monitor.frag.qsb shaders/icon.frag.qsb)
endif()

# Run from the build tree: copy the Qt runtime next to the executable.
# FFmpeg's DLLs and what they load, next to the executable.
if(FLUX_BROADCASTER_FFMPEG)
    set(FLUX_FFMPEG_RUNTIME avformat-62 avcodec-62 avutil-60 swresample-6 swscale-9)
    # RIST: our own build loads librist from beside it.
    if(EXISTS "${FLUX_FFMPEG_BIN_DIR}/librist.dll")
        list(APPEND FLUX_FFMPEG_RUNTIME librist)
    endif()
else()
    set(FLUX_FFMPEG_RUNTIME avformat-62 avcodec-62 avutil-60 swresample-6 swscale-9 zlib librist srt libx264-164)
endif()
foreach(dll IN LISTS FLUX_FFMPEG_RUNTIME)
    add_custom_command(TARGET flux-broadcaster POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FLUX_FFMPEG_BIN_DIR}/${dll}.dll" "$<TARGET_FILE_DIR:flux-broadcaster>"
        VERBATIM)
endforeach()

foreach(target IN ITEMS flux-broadcaster flux-broadcaster-tests)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FLUX_BROADCASTER_DEPS}/bin/datachannel.dll"
                "${FLUX_BROADCASTER_DEPS}/bin/libx264-164.dll" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
endforeach()

# The virtual camera's filter, next to the program.
foreach(target IN ITEMS flux-broadcaster flux-broadcaster-tests)
    add_dependencies(${target} flux-virtualcam)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:flux-virtualcam>" "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
endforeach()

# Game capture's hook, injector and offset programs (OBS Studio's signed files,
# GPL-2.0 or later, with their SOURCE.txt), in "game-capture" next to the program.
set(FLUX_GAME_CAPTURE_FILES "${FLUX_REPOSITORY_ROOT}/../Deps/obs-game-capture" CACHE PATH
    "Folder with OBS Studio's game capture files")
if(EXISTS "${FLUX_GAME_CAPTURE_FILES}/graphics-hook64.dll")
    add_custom_command(TARGET flux-broadcaster POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${FLUX_GAME_CAPTURE_FILES}" "$<TARGET_FILE_DIR:flux-broadcaster>/game-capture"
        VERBATIM)
else()
    message(WARNING "No game capture files in ${FLUX_GAME_CAPTURE_FILES}: Game Capture will need an installed OBS Studio.")
endif()

# The virtual sets' models and textures (Flux Motion's), next to the program.
add_custom_command(TARGET flux-broadcaster POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${FLUX_REPOSITORY_ROOT}/apps/flux-motion/data/virtual-sets" "$<TARGET_FILE_DIR:flux-broadcaster>/virtual-sets"
    VERBATIM)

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
