#pragma once

/* What the Broadcaster and its virtual camera (a DirectShow filter loaded by
 * other programs) share: the class of the filter, where it is registered and
 * the memory the pictures cross in. NV12, BT.709 limited range.
 *
 * The producer writes slot (frames % kSlots), then counts it in `frames`; a
 * reader copies slot (frames - 1) % kSlots and keeps the copy if fewer than
 * kSlots - 1 more were counted meanwhile. */

#include <windows.h>

#include <cstdint>

namespace flux::broadcaster::vcam {

/* {7A3C1E54-9D2B-4C8E-B1F0-52A6D4E9C317} */
inline constexpr GUID kFilterClass = {0x7a3c1e54, 0x9d2b, 0x4c8e, {0xb1, 0xf0, 0x52, 0xa6, 0xd4, 0xe9, 0xc3, 0x17}};
inline constexpr wchar_t kFilterClassText[] = L"{7A3C1E54-9D2B-4C8E-B1F0-52A6D4E9C317}";
/* CLSID_VideoInputDeviceCategory */
inline constexpr wchar_t kCategoryText[] = L"{860BB310-5D01-11D0-BD3B-00A0C911CE86}";
inline constexpr wchar_t kDeviceName[] = L"Flux Broadcaster Virtual Camera";
/* HKCU: width, height and fps of the last run, for a program that opens the
 * camera while the Broadcaster does not send. */
inline constexpr wchar_t kSettingsKey[] = L"Software\\FluxSuite\\VirtualCamera";

inline constexpr wchar_t kMappingName[] = L"FluxBroadcasterVirtualCamera";
inline constexpr std::uint32_t kMagic = 0x4d435846; /* "FXCM" */
inline constexpr std::uint32_t kSlots = 3;
inline constexpr std::uint32_t kMaxSide = 1920;
inline constexpr std::uint32_t kSlotBytes = kMaxSide * kMaxSide * 3 / 2;

struct Header {
    std::uint32_t magic;
    std::uint32_t width, height, fps;
    volatile std::uint64_t frames;
    volatile std::uint64_t tick; /* GetTickCount64 of the last picture; 0: stopped */
};

inline constexpr std::uint32_t kHeaderBytes = 4096;
inline constexpr std::uint64_t kMappingBytes = kHeaderBytes + std::uint64_t(kSlots) * kSlotBytes;

/* The sound that goes with it, a second device: the program's master, 48 kHz
 * stereo 16 bit, in a ring. The producer writes, then counts the frames in
 * `written`; a reader follows a little behind. */
/* {7A3C1E55-9D2B-4C8E-B1F0-52A6D4E9C317} */
inline constexpr GUID kAudioFilterClass = {0x7a3c1e55, 0x9d2b, 0x4c8e, {0xb1, 0xf0, 0x52, 0xa6, 0xd4, 0xe9, 0xc3, 0x17}};
inline constexpr wchar_t kAudioFilterClassText[] = L"{7A3C1E55-9D2B-4C8E-B1F0-52A6D4E9C317}";
/* CLSID_AudioInputDeviceCategory */
inline constexpr wchar_t kAudioCategoryText[] = L"{33D9A762-90C8-11D0-BD43-00A0C911CE86}";
inline constexpr wchar_t kAudioDeviceName[] = L"Flux Broadcaster Virtual Camera Audio";
inline constexpr wchar_t kAudioMappingName[] = L"FluxBroadcasterVirtualCameraAudio";
inline constexpr std::uint32_t kAudioMagic = 0x55415846; /* "FXAU" */
inline constexpr std::uint32_t kAudioRate = 48000;
inline constexpr std::uint32_t kRingFrames = 48000;

struct AudioHeader {
    std::uint32_t magic;
    volatile std::uint64_t written; /* frames so far */
    volatile std::uint64_t tick;    /* GetTickCount64 of the last block; 0: stopped */
};

inline constexpr std::uint64_t kAudioMappingBytes = kHeaderBytes + std::uint64_t(kRingFrames) * 4;

} // namespace flux::broadcaster::vcam
