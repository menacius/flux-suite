cmake_minimum_required(VERSION 3.24)
project(flux-render LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT WIN32)
    message(FATAL_ERROR "Flux Render targets Windows (D3D12) for now")
endif()

# Shaders: HLSL compiled by dxc (Windows SDK, shader model 6.5 for RayQuery)
# into headers with the bytecode, one per entry point.
find_program(FLUX_DXC dxc
    HINTS "$ENV{WindowsSdkVerBinPath}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
          "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
    REQUIRED)
set(FLUX_RENDER_HLSL "${CMAKE_CURRENT_SOURCE_DIR}/shaders/raytrace.hlsl")
set(FLUX_RENDER_SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
set(FLUX_RENDER_HEADERS)
foreach(entry cs_trace cs_temporal cs_filter cs_resolve cs_glow_down cs_glow_blur cs_lens cs_composite
        cs_antialias cs_guides cs_reconstructed cs_live cs_live_soft)
    set(header "${FLUX_RENDER_SHADER_DIR}/raytrace_${entry}.h")
    add_custom_command(OUTPUT "${header}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${FLUX_RENDER_SHADER_DIR}"
        COMMAND "${FLUX_DXC}" /nologo /T cs_6_5 /E ${entry} /O3 /WX /Vn g_${entry}
                /Fh "${header}" "${FLUX_RENDER_HLSL}"
        DEPENDS "${FLUX_RENDER_HLSL}"
        COMMENT "dxc ${entry}"
        VERBATIM)
    list(APPEND FLUX_RENDER_HEADERS "${header}")
endforeach()

add_library(flux-render STATIC
    include/flux-render/scene.h
    include/flux-render/ies.h
    include/flux-render/shader-progress.h
    include/flux-render/camera-motion.h
    include/flux-render/renderer.h
    include/flux-render/loaders.h
    include/flux-render/sets.h
    src/sets.cpp
    src/renderer.cpp
    src/reconstruction.h
    src/reconstruction.cpp
    src/fsr.cpp
    include/flux-render/reconstruction-abi.h
    src/loaders.cpp
    ${FLUX_RENDER_HEADERS})
target_include_directories(flux-render PUBLIC include PRIVATE "${FLUX_RENDER_SHADER_DIR}")
target_link_libraries(flux-render PUBLIC d3d12 dxgi windowscodecs ole32)
target_compile_definitions(flux-render PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
if(MSVC)
    target_compile_options(flux-render PRIVATE /W4 /utf-8)
endif()

# AMD FSR 3.1: MIT licence, so its headers are compiled in and the packages carry
# its DLL. Without the SDK the library is built without it.
set(FLUX_FIDELITYFX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../Deps/fidelityfx-1.1.4" CACHE PATH
    "AMD FidelityFX SDK 1.1: include (ffx-api), bin/amd_fidelityfx_dx12.dll")
if(EXISTS "${FLUX_FIDELITYFX_ROOT}/include/ffx_api/ffx_upscale.h")
    set(FLUX_RENDER_FSR ON)
    target_include_directories(flux-render SYSTEM PRIVATE "${FLUX_FIDELITYFX_ROOT}/include")
    target_compile_definitions(flux-render PRIVATE FLUX_RENDER_FSR=1)
endif()

# Ray reconstruction and upscaling by NVIDIA DLSS: a module of its own beside the program, made
# only where the SDK is. Its licence and the GPL do not go together, so the
# packages of Flux Suite leave its DLLs out (LICENSES, THIRD_PARTY_NOTICES.md).
set(FLUX_DLSS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../Deps/dlss-310.9.16" CACHE PATH
    "NVIDIA DLSS SDK: include, lib/nvsdk_ngx_d.lib, bin/nvngx_dlssd.dll, bin/nvngx_dlss.dll")
if(EXISTS "${FLUX_DLSS_ROOT}/lib/nvsdk_ngx_d.lib" AND NOT TARGET flux-ray-reconstruction)
    add_library(flux-ray-reconstruction MODULE reconstruction/dlss.cpp)
    target_include_directories(flux-ray-reconstruction PRIVATE include)
    target_include_directories(flux-ray-reconstruction SYSTEM PRIVATE "${FLUX_DLSS_ROOT}/include")
    target_link_libraries(flux-ray-reconstruction PRIVATE "${FLUX_DLSS_ROOT}/lib/nvsdk_ngx_d.lib" d3d12 dxgi)
    target_compile_definitions(flux-ray-reconstruction PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    if(MSVC)
        target_compile_options(flux-ray-reconstruction PRIVATE /W4 /utf-8)
    endif()
endif()

# Puts the module and the DLLs beside a program of the build tree.
function(flux_render_add_reconstruction target)
    if(TARGET flux-ray-reconstruction)
        add_dependencies(${target} flux-ray-reconstruction)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:flux-ray-reconstruction>"
                    "${FLUX_DLSS_ROOT}/bin/nvngx_dlssd.dll" "${FLUX_DLSS_ROOT}/bin/nvngx_dlss.dll"
                    "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
    if(EXISTS "${FLUX_FIDELITYFX_ROOT}/bin/amd_fidelityfx_dx12.dll")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FLUX_FIDELITYFX_ROOT}/bin/amd_fidelityfx_dx12.dll"
                    "$<TARGET_FILE_DIR:${target}>"
            VERBATIM)
    endif()
endfunction()

option(FLUX_RENDER_PREVIEW "Build flux-render-preview" ${PROJECT_IS_TOP_LEVEL})
if(FLUX_RENDER_PREVIEW)
    add_executable(flux-render-preview tests/preview.cpp)
    target_link_libraries(flux-render-preview PRIVATE flux-render)
    flux_render_add_reconstruction(flux-render-preview)
    if(MSVC)
        target_compile_options(flux-render-preview PRIVATE /W4 /utf-8)
    endif()
endif()
