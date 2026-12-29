#pragma once

/* What the capture hook that runs inside a game and the program that shows
 * its pictures share: names and memory layouts of OBS Studio's graphics hook
 * (shared/obs-hook-config/graphics-hook-info.h, hook version 1.x; GPL-2.0 or
 * later, Copyright (C) the OBS Project). The Broadcaster uses OBS's own
 * signed hook, injector and offset programs: anti-cheat systems know them.
 * This header must stay as they expect it. */

#include <cstdint>

namespace flux::broadcaster::engine::hook {

/* Each name is followed by the game's process id. */
inline constexpr wchar_t kEventRestart[] = L"CaptureHook_Restart";
inline constexpr wchar_t kEventStop[] = L"CaptureHook_Stop";
inline constexpr wchar_t kEventReady[] = L"CaptureHook_HookReady";
inline constexpr wchar_t kEventExit[] = L"CaptureHook_Exit";
inline constexpr wchar_t kEventInit[] = L"CaptureHook_Initialize";
inline constexpr wchar_t kKeepAlive[] = L"CaptureHook_KeepAlive";
inline constexpr wchar_t kTextureMutex1[] = L"CaptureHook_TextureMutex1";
inline constexpr wchar_t kTextureMutex2[] = L"CaptureHook_TextureMutex2";
inline constexpr wchar_t kHookInfo[] = L"CaptureHook_HookInfo";
/* _<window>_<map id> */
inline constexpr wchar_t kTexture[] = L"CaptureHook_Texture";

inline constexpr std::uint32_t kHookMajor = 1;

#pragma pack(push, 8)

struct D3D8Offsets {
    std::uint32_t present;
};
struct D3D9Offsets {
    std::uint32_t present, present_ex, present_swap, d3d9_clsoff, is_d3d9ex_clsoff;
};
struct D3D12Offsets {
    std::uint32_t execute_command_lists;
};
struct DxgiOffsets {
    std::uint32_t present, resize, present1;
};
struct DxgiOffsets2 {
    std::uint32_t release;
};
struct DDrawOffsets {
    std::uint32_t surface_create, surface_restore, surface_release, surface_unlock, surface_blt, surface_flip,
        surface_set_palette, palette_set_entries;
};

struct ShmemData {
    volatile int last_tex;
    std::uint32_t tex1_offset, tex2_offset;
};
struct ShtexData {
    std::uint32_t tex_handle;
};

enum CaptureType : std::uint32_t { kMemory, kTexture_ };

struct GraphicsOffsets {
    D3D8Offsets d3d8;
    D3D9Offsets d3d9;
    DxgiOffsets dxgi;
    DDrawOffsets ddraw;
    DxgiOffsets2 dxgi2;
    D3D12Offsets d3d12;
};

struct HookInfo {
    std::uint32_t hook_ver_major, hook_ver_minor;
    CaptureType type;
    std::uint32_t window, format, cx, cy, unused_base_cx, unused_base_cy, pitch, map_id, map_size;
    bool flip;
    std::uint64_t frame_interval; /* nanoseconds */
    bool unused_use_scale, force_shmem, capture_overlay, allow_srgb_alias;
    GraphicsOffsets offsets;
    std::uint32_t reserved[126];
};
static_assert(sizeof(HookInfo) == 648, "ABI compatibility");

#pragma pack(pop)

} // namespace flux::broadcaster::engine::hook
