cmake_minimum_required(VERSION 3.24)
if(NOT DEFINED FLUX_REPOSITORY_ROOT)
    get_filename_component(FLUX_REPOSITORY_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
endif()
include("${FLUX_REPOSITORY_ROOT}/cmake/FluxVersion.cmake")
flux_read_version("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt" FLUX_VISION_VERSION_LABEL)
flux_extract_numeric_version("${FLUX_VISION_VERSION_LABEL}" FLUX_VISION_NUMERIC_VERSION)
project(flux-vision VERSION ${FLUX_VISION_NUMERIC_VERSION} LANGUAGES CXX)
flux_extract_semver("${FLUX_VISION_VERSION_LABEL}" FLUX_VISION_SEMANTIC_VERSION)
flux_generate_rc_version_header("${CMAKE_CURRENT_SOURCE_DIR}/VERSION.txt" "${CMAKE_CURRENT_BINARY_DIR}/generated")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT TARGET flux-broadcaster-engine)
    message(FATAL_ERROR "Flux Vision is built from the workspace root (FLUX_BUILD_VISION): it needs Flux Broadcaster's engine")
endif()
if(MSVC)
    add_compile_options(/FS /utf-8)
endif()

find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 Widgets Svg LinguistTools)
qt_standard_project_setup(REQUIRES 6.7)

# The FFmpeg the engine was found with.
get_filename_component(FLUX_FFMPEG_LIB_DIR "${FLUX_avformat_LIBRARY}" DIRECTORY)
get_filename_component(FLUX_FFMPEG_BIN_DIR "${FLUX_FFMPEG_LIB_DIR}/../bin" ABSOLUTE)

# The project, its edits, the media, and the picture and sound of a sequence.
# Without a window: the program, the renderer Flux Encoder runs and the tests
# are all made of it.
add_library(flux-vision-core STATIC
    src/core/audio/audio-cache.cpp
    src/core/audio/audio-cache.h
    src/core/audio/audio-mix.cpp
    src/core/audio/vst-rack.cpp
    src/core/audio/vst-rack.h
    src/core/audio/audio-mix.h
    src/core/model/project.cpp
    src/core/model/project.h
    src/core/model/edit.cpp
    src/core/montage/listen.cpp
    src/core/montage/listen.h
    src/core/montage/montage.cpp
    src/core/montage/montage.h
    src/core/motion/motion-server.cpp
    src/core/motion/title-parts.cpp
    src/core/motion/title-parts.h
    src/core/motion/new-title.cpp
    src/core/motion/new-title.h
    src/core/motion/motion-server.h
    src/core/model/edit.h
    src/core/model/multicam.cpp
    src/core/model/multicam.h
    src/core/media/ffmpeg.cpp
    src/core/media/ffmpeg.h
    src/core/media/probe.cpp
    src/core/media/probe.h
    src/core/media/look.cpp
    src/core/media/look.h
    src/core/media/proxy.cpp
    src/core/media/proxy.h
    src/core/model/exchange.cpp
    src/core/model/exchange.h
    src/core/audio/loudness.cpp
    src/core/audio/loudness.h
    src/core/media/frame-reader.cpp
    src/core/media/frame-reader.h
    src/core/render/frame-source.cpp
    src/core/render/frame-source.h
    src/core/render/renderer.cpp
    src/core/render/renderer.h
    src/core/render/text-picture.cpp
    src/core/render/text-picture.h
    src/core/render/transition-shaders.h
    src/core/render/transitions.cpp
    src/core/render/transitions.h
)
target_include_directories(flux-vision-core PUBLIC src)
target_include_directories(flux-vision-core SYSTEM PUBLIC "${FLUX_FFMPEG_INCLUDE_DIR}")
target_link_libraries(flux-vision-core PUBLIC flux-broadcaster-engine Qt6::Core Qt6::Gui)
if(MSVC)
    target_compile_options(flux-vision-core PRIVATE /bigobj /W4 /wd4100 /wd4458)
endif()

add_executable(flux-vision-model-tests tests/model-tests.cpp)
target_link_libraries(flux-vision-model-tests PRIVATE flux-vision-core)
add_test(NAME flux-vision-model COMMAND flux-vision-model-tests)

add_executable(flux-vision-audio-tests tests/audio-tests.cpp)
target_link_libraries(flux-vision-audio-tests PRIVATE flux-vision-core)
add_test(NAME flux-vision-audio COMMAND flux-vision-audio-tests)

# Needs Flux Motion's renderer (FLUX_VISION_MOTION_RENDERER); passes without.
add_executable(flux-vision-motion-tests tests/motion-tests.cpp)
target_link_libraries(flux-vision-motion-tests PRIVATE flux-vision-core)
target_compile_definitions(flux-vision-motion-tests PRIVATE FLUX_TEST_BLANK_TITLE="${CMAKE_CURRENT_SOURCE_DIR}/resources/new-graphic.json")
add_test(NAME flux-vision-motion COMMAND flux-vision-motion-tests)

# With the GPU: pictures drawn and looked at. The files they read are made by
# ffmpeg, beside the FFmpeg the engine is built with.
add_executable(flux-vision-render-tests tests/render-tests.cpp)
target_link_libraries(flux-vision-render-tests PRIVATE flux-vision-core)
target_compile_definitions(flux-vision-render-tests PRIVATE FLUX_TEST_FFMPEG="${FLUX_FFMPEG_BIN_DIR}/ffmpeg.exe")
add_test(NAME flux-vision-render COMMAND flux-vision-render-tests)

# What every program here needs beside it to start: Qt, FFmpeg and the
# engine's own libraries.
file(GLOB FLUX_VISION_FFMPEG_RUNTIME "${FLUX_FFMPEG_BIN_DIR}/*.dll")
function(flux_vision_runtime target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                $<TARGET_FILE:Qt6::Core> $<TARGET_FILE:Qt6::Gui> ${FLUX_VISION_FFMPEG_RUNTIME}
                "${FLUX_BROADCASTER_DEPS}/bin/datachannel.dll" "${FLUX_BROADCASTER_DEPS}/bin/libx264-164.dll"
                "$<TARGET_FILE_DIR:${target}>"
        VERBATIM)
endfunction()
foreach(target IN ITEMS flux-vision-model-tests flux-vision-audio-tests flux-vision-motion-tests flux-vision-render-tests)
    flux_vision_runtime(${target})
endforeach()
add_custom_command(TARGET flux-vision-render-tests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:flux-vision-render-tests>/platforms"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_FILE:Qt6::QMinimalIntegrationPlugin>
            "$<TARGET_FILE_DIR:flux-vision-render-tests>/platforms"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${FLUX_REPOSITORY_ROOT}/apps/flux-motion/data/virtual-sets"
            "$<TARGET_FILE_DIR:flux-vision-render-tests>/virtual-sets"
    VERBATIM)

# ---------------------------------------------------------------------------
# The program. Its controls, themes, icons and settings are the Broadcaster's:
# those files are copied into the build folder with the module's name changed,
# so that both look and work the same and there is one of each to look after.
set(FLUX_VISION_SHARED_FROM "${FLUX_REPOSITORY_ROOT}/apps/flux-broadcaster")
set(FLUX_VISION_SHARED "${CMAKE_CURRENT_BINARY_DIR}/shared")
function(flux_vision_share from to)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FLUX_VISION_SHARED_FROM}/${from}")
    file(READ "${FLUX_VISION_SHARED_FROM}/${from}" text)
    string(REPLACE "Flux.Broadcaster" "Flux.Vision" text "${text}")
    string(REPLACE "\"../engine/" "\"engine/" text "${text}")
    # Writing on the accent is dark here; on red it stays white.
    string(REPLACE "Qt.colorEqual(tone, Theme.accent) || Qt.colorEqual(tone, Theme.live) ? Theme.onAccent"
        "Qt.colorEqual(tone, Theme.live) ? \"#ffffff\" : Qt.colorEqual(tone, Theme.accent) ? Theme.onAccent" text "${text}")
    string(REPLACE "textColor: Theme.onAccent" "textColor: dialog.destructive ? \"#ffffff\" : Theme.onAccent" text "${text}")
    string(REPLACE "FLUX_BROADCASTER_LAYOUTS" "FLUX_VISION_LAYOUTS" text "${text}")
    # Only when it is another: the build looks at the time of the file.
    set(old "")
    if(EXISTS "${FLUX_VISION_SHARED}/${to}")
        file(READ "${FLUX_VISION_SHARED}/${to}" old)
    endif()
    if(NOT old STREQUAL text)
        file(WRITE "${FLUX_VISION_SHARED}/${to}" "${text}")
    endif()
endfunction()

# The themes, with the colour of this program's own icon in place of the
# Broadcaster's blue: one pair for dark, one for light. Writing on it is dark.
# The warnings go towards yellow, so as not to look like it.
function(flux_vision_theme name)
    set(from "${FLUX_VISION_SHARED_FROM}/resources/themes/${name}.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${from}")
    file(READ "${from}" text)
    while(ARGN)
        list(POP_FRONT ARGN key value)
        string(JSON text SET "${text}" colors ${key} "\"${value}\"")
    endwhile()
    file(CONFIGURE OUTPUT "${FLUX_VISION_SHARED}/themes/${name}.json" CONTENT "${text}" @ONLY)
endfunction()
flux_vision_theme(dark accent "#f09a35" accentHover "#ffb454" accentPressed "#d9780f" accentText "#ffc67d" accentBright "#ffb454"
    selection "#553712" onAccent "#1b1204" warning "#e3d04e")
flux_vision_theme(light accent "#e88a22" accentHover "#d9780f" accentPressed "#bd660a" accentText "#9c5204" accentBright "#d9780f"
    selection "#fbe2c2" onAccent "#1b1204" warning "#857200")

set(FLUX_VISION_SHARED_SOURCES)
foreach(name IN ITEMS theme-manager app-settings language screen-picker vst3-catalog filter-catalog layout-store)
    foreach(suffix IN ITEMS cpp h)
        flux_vision_share("src/ui/${name}.${suffix}" "${name}.${suffix}")
        list(APPEND FLUX_VISION_SHARED_SOURCES "${FLUX_VISION_SHARED}/${name}.${suffix}")
    endforeach()
endforeach()
set(FLUX_VISION_QML)
foreach(name IN ITEMS Theme FluxIcon FluxButton Panel PairHandle FluxSlider FluxRangeSlider FluxWindow FluxMenu FluxMenuItem
        FluxMenuSeparator FluxDialog FluxSwitch SelectableRow IconToggle NumberField Relief WindowFooter SettingRow
        SettingChoice FormTabs FormHeading FormHint FormCheck FormLabel FormNumberBox FormChoice FormField
        FluxColorPicker FluxColorPopup ScreenPickerOverlay
        DockManager DockArea DockStack DockBadge DockWindow TabGroup LayoutMenu ViewButton ProgressLine ActivityPopup ActivityStatus)
    flux_vision_share("qml/${name}.qml" "qml/${name}.qml")
    list(APPEND FLUX_VISION_QML "${FLUX_VISION_SHARED}/qml/${name}.qml")
endforeach()
file(GLOB FLUX_VISION_OWN_QML CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml")
list(APPEND FLUX_VISION_QML ${FLUX_VISION_OWN_QML})
foreach(file IN LISTS FLUX_VISION_QML)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
set_source_files_properties("${FLUX_VISION_SHARED}/qml/Theme.qml" "${CMAKE_CURRENT_SOURCE_DIR}/qml/TimelineHelper.qml"
    "${CMAKE_CURRENT_SOURCE_DIR}/qml/Commands.qml" PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_executable(flux-vision WIN32
    resources/flux-vision.rc
    src/app/main.cpp
)
set_target_properties(flux-vision PROPERTIES OUTPUT_NAME "Flux Vision")
target_include_directories(flux-vision PRIVATE "${FLUX_VISION_SHARED}" src src/app "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${FLUX_SUITE_COMMON_DIR}/Shared")
target_link_libraries(flux-vision PRIVATE flux-vision-core
    Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Widgets Qt6::Svg Qt6::GuiPrivate Qt6::CorePrivate)
target_compile_definitions(flux-vision PRIVATE FLUX_VISION_SEMANTIC_VERSION="${FLUX_VISION_SEMANTIC_VERSION}")
if(MSVC)
    target_compile_options(flux-vision PRIVATE /bigobj)
endif()

qt_add_qml_module(flux-vision
    URI Flux.Vision
    VERSION 1.0
    QML_FILES ${FLUX_VISION_QML}
    SOURCES
        ${FLUX_VISION_SHARED_SOURCES}
        src/core/plugins.cpp
        src/core/plugins.h
        src/app/audio-out.cpp
        src/app/audio-out.h
        src/app/catalog.cpp
        src/app/channel-wave.h
        src/app/catalog.h
        src/app/editor.cpp
        src/app/editor.h
        src/app/editor-auto.cpp
        src/app/editor-clip.cpp
        src/app/editor-edit.cpp
        src/app/editor-export.cpp
        src/app/editor-media.cpp
        src/app/editor-more.cpp
        src/app/editor-attributes.cpp
        src/app/editor-caption.cpp
        src/app/editor-start.cpp
        src/app/editor-vst.cpp
        src/app/looking.cpp
        src/app/looking.h
        src/app/monitor-item.cpp
        src/app/monitor-item.h
        src/app/recorder.cpp
        src/app/recorder.h
        src/app/player.cpp
        src/app/player.h
        src/app/thumb-item.h
        src/app/timeline-item.cpp
        src/app/timeline-item.h
        src/app/workspace.h
        "${FLUX_SUITE_COMMON_DIR}/Shared/flux-encoder-client.cpp"
        "${FLUX_SUITE_COMMON_DIR}/Shared/flux-encoder-client.h"
)

qt_add_resources(flux-vision "flux_vision_app_icon" PREFIX "/" BASE resources FILES resources/flux-vision-icon.svg resources/new-graphic.json)
file(GLOB FLUX_VISION_ICONS CONFIGURE_DEPENDS "${FLUX_VISION_SHARED_FROM}/resources/icons/*.svg" resources/icons/*.svg)
foreach(file IN LISTS FLUX_VISION_ICONS)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
qt_add_resources(flux-vision "flux_vision_icons" PREFIX "/icons" FILES ${FLUX_VISION_ICONS})
file(GLOB FLUX_VISION_SET_PICTURES CONFIGURE_DEPENDS "${FLUX_VISION_SHARED_FROM}/resources/virtual-sets/*.jpg")
qt_add_resources(flux-vision "flux_vision_set_pictures" PREFIX "/virtual-sets"
    BASE "${FLUX_VISION_SHARED_FROM}/resources/virtual-sets" FILES ${FLUX_VISION_SET_PICTURES})
qt_add_resources(flux-vision "flux_vision_themes" PREFIX "/themes"
    BASE "${FLUX_VISION_SHARED}/themes"
    FILES "${FLUX_VISION_SHARED}/themes/dark.json" "${FLUX_VISION_SHARED}/themes/light.json")
qt_add_resources(flux-vision "flux_vision_shaders" PREFIX "/" BASE "${FLUX_VISION_SHARED_FROM}"
    FILES "${FLUX_VISION_SHARED_FROM}/shaders/monitor.vert.qsb" "${FLUX_VISION_SHARED_FROM}/shaders/monitor.frag.qsb"
          "${FLUX_VISION_SHARED_FROM}/shaders/icon.frag.qsb")

# The Broadcaster's translation for the shared parts, and this program's own.
set(FLUX_VISION_QM)
foreach(name IN ITEMS flux-broadcaster_el flux-vision_el)
    if(name MATCHES "broadcaster")
        set(ts "${FLUX_VISION_SHARED_FROM}/i18n/${name}.ts")
    else()
        set(ts "${CMAKE_CURRENT_SOURCE_DIR}/i18n/${name}.ts")
    endif()
    set(qm "${CMAKE_CURRENT_BINARY_DIR}/i18n/${name}.qm")
    add_custom_command(OUTPUT "${qm}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/i18n"
        COMMAND Qt6::lrelease "${ts}" -qm "${qm}"
        DEPENDS "${ts}" VERBATIM)
    set_source_files_properties("${qm}" PROPERTIES QT_RESOURCE_ALIAS "${name}.qm")
    list(APPEND FLUX_VISION_QM "${qm}")
endforeach()
qt_add_resources(flux-vision "flux_vision_translations" PREFIX "/i18n" FILES ${FLUX_VISION_QM})
add_custom_target(flux-vision-update-translations
    COMMAND Qt6::lupdate qml src -extensions qml,cpp,h -locations relative -ts i18n/flux-vision_el.ts
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" VERBATIM)

flux_render_add_reconstruction(flux-vision)
option(FLUX_VISION_DRIVER "Let a script drive Flux Vision's window (for checking it; never in a release)" OFF)
if(FLUX_VISION_DRIVER)
    target_compile_definitions(flux-vision PRIVATE FLUX_VISION_DRIVER)
endif()

# The film without the window, for Flux Encoder. Beside the program, with the
# same plugins, virtual sets and libraries.
add_executable(flux-vision-renderer
    resources/flux-vision-renderer.rc
    src/core/plugins.cpp
    src/core/plugins.h
    src/render-program/main.cpp
)
target_include_directories(flux-vision-renderer PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(flux-vision-renderer PRIVATE flux-vision-core)
flux_render_add_reconstruction(flux-vision-renderer)
add_custom_command(TARGET flux-vision-renderer POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:flux-vision-renderer>/platforms"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_FILE:Qt6::QMinimalIntegrationPlugin>
            "$<TARGET_FILE_DIR:flux-vision-renderer>/platforms"
    VERBATIM)
add_dependencies(flux-vision flux-vision-renderer)

flux_vision_runtime(flux-vision)
add_custom_command(TARGET flux-vision POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${FLUX_REPOSITORY_ROOT}/apps/flux-motion/data/virtual-sets"
            "$<TARGET_FILE_DIR:flux-vision>/virtual-sets"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/plugins" "$<TARGET_FILE_DIR:flux-vision>/plugins"
    VERBATIM)
find_program(FLUX_WINDEPLOYQT windeployqt HINTS "${QT6_INSTALL_PREFIX}/bin" "${Qt6_DIR}/../../../bin")
if(FLUX_WINDEPLOYQT)
    add_custom_command(TARGET flux-vision POST_BUILD
        COMMAND "${FLUX_WINDEPLOYQT}" --no-translations --no-system-d3d-compiler --verbose 0
                --qmldir "${FLUX_VISION_SHARED}/qml" --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/qml" "$<TARGET_FILE:flux-vision>"
        COMMENT "Deploying the Qt runtime for Flux Vision" VERBATIM)
endif()
