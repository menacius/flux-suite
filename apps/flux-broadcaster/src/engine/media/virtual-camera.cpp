#include "virtual-camera.h"

#include "../../virtual-camera/vcam-shared.h"

#include <sddl.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>

namespace flux::broadcaster::media {

namespace {

bool set_value(const std::wstring &key, const wchar_t *name, const std::wstring &value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

void set_number(const wchar_t *name, DWORD value)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, vcam::kSettingsKey, name, REG_DWORD, &value, sizeof(value));
}

} // namespace

void virtual_camera_size(std::uint32_t &width, std::uint32_t &height)
{
    const std::uint32_t side = std::max({width, height, 1u});
    if (side > vcam::kMaxSide) {
        width = std::uint32_t(std::uint64_t(width) * vcam::kMaxSide / side);
        height = std::uint32_t(std::uint64_t(height) * vcam::kMaxSide / side);
    }
    width = std::max(64u, width & ~3u);
    height = std::max(64u, height & ~1u);
}

bool install_virtual_camera(std::string &error)
{
    namespace fs = std::filesystem;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const fs::path shipped = fs::path(exe).parent_path() / L"flux-virtualcam.dll";
    std::error_code code;
    const std::uintmax_t size = fs::file_size(shipped, code);
    if (code) {
        error = "flux-virtualcam.dll is missing beside the program.";
        return false;
    }
    const auto stamp = fs::last_write_time(shipped, code).time_since_epoch().count();

    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        error = "The user's data folder was not found.";
        return false;
    }
    const fs::path folder = fs::path(local) / L"FluxSuite" / L"VirtualCamera";
    CoTaskMemFree(local);
    fs::create_directories(folder, code);
    /* A name of its own for each build: an older one may be locked. */
    const fs::path installed =
        folder / (L"flux-virtualcam-" + std::to_wstring(size) + L"-" + std::to_wstring(stamp) + L".dll");
    if (!fs::exists(installed, code) && !fs::copy_file(shipped, installed, code)) {
        error = "The virtual camera could not be copied: " + code.message();
        return false;
    }
    /* Older copies nothing holds open. */
    for (const fs::directory_entry &entry : fs::directory_iterator(folder, code))
        if (entry.path() != installed)
            fs::remove(entry.path(), code);

    const std::wstring classes = L"Software\\Classes\\CLSID\\";
    const auto add = [&](const wchar_t *id, const wchar_t *category, const wchar_t *name) {
        const std::wstring own = classes + id;
        const std::wstring instance = classes + category + L"\\Instance\\" + id;
        return set_value(own, nullptr, name) && set_value(own + L"\\InprocServer32", nullptr, installed.wstring()) &&
               set_value(own + L"\\InprocServer32", L"ThreadingModel", L"Both") &&
               set_value(instance, L"FriendlyName", name) && set_value(instance, L"CLSID", id);
    };
    if (!add(vcam::kFilterClassText, vcam::kCategoryText, vcam::kDeviceName) ||
        !add(vcam::kAudioFilterClassText, vcam::kAudioCategoryText, vcam::kAudioDeviceName)) {
        error = "The virtual camera could not be registered.";
        return false;
    }
    return true;
}

namespace {

/* Programs of this user read it, those that run with low rights too. */
HANDLE shared_memory(const wchar_t *name, std::uint64_t bytes)
{
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, FALSE};
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;OW)(A;;GA;;;SY)(A;;GR;;;IU)S:(ML;;NW;;;LW)",
                                                         SDDL_REVISION_1, &attributes.lpSecurityDescriptor, nullptr);
    const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, DWORD(bytes >> 32),
                                              DWORD(bytes), name);
    LocalFree(attributes.lpSecurityDescriptor);
    return mapping;
}

} // namespace

std::shared_ptr<VirtualCameraAudio> VirtualCameraAudio::create()
{
    auto audio = std::make_shared<VirtualCameraAudio>();
    audio->m_mapping = shared_memory(vcam::kAudioMappingName, vcam::kAudioMappingBytes);
    if (!audio->m_mapping)
        return nullptr;
    audio->m_view = static_cast<std::uint8_t *>(MapViewOfFile(audio->m_mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    if (!audio->m_view)
        return nullptr;
    auto *header = reinterpret_cast<vcam::AudioHeader *>(audio->m_view);
    /* A reader may still hold the memory of a run before: start over. */
    header->written = 0;
    header->tick = GetTickCount64();
    MemoryBarrier();
    header->magic = vcam::kAudioMagic;
    return audio;
}

VirtualCameraAudio::~VirtualCameraAudio()
{
    if (m_view) {
        reinterpret_cast<vcam::AudioHeader *>(m_view)->tick = 0;
        UnmapViewOfFile(m_view);
    }
    if (m_mapping)
        CloseHandle(m_mapping);
}

void VirtualCameraAudio::push(const float *samples, std::uint32_t frames)
{
    auto *header = reinterpret_cast<vcam::AudioHeader *>(m_view);
    auto *ring = reinterpret_cast<std::int16_t *>(m_view + vcam::kHeaderBytes);
    const std::uint64_t written = header->written;
    for (std::uint32_t i = 0; i < frames; ++i) {
        const std::size_t at = std::size_t((written + i) % vcam::kRingFrames) * 2;
        for (int c = 0; c < 2; ++c)
            ring[at + c] = std::int16_t(std::clamp(samples[i * 2 + c], -1.0f, 1.0f) * 32767.0f);
    }
    MemoryBarrier();
    header->written = written + frames;
    header->tick = GetTickCount64();
}

std::shared_ptr<VirtualCameraSink> VirtualCameraSink::create(engine::D3D12Context &context, std::uint32_t width,
                                                             std::uint32_t height, std::uint32_t fps)
{
    VideoEncoderSettings settings;
    settings.width = width;
    settings.height = height;
    virtual_camera_size(settings.width, settings.height);
    settings.fpsNum = std::max(1u, fps);
    settings.fpsDen = 1;
    settings.color = VideoColor::Sdr;
    return std::make_shared<VirtualCameraSink>(context, settings);
}

VirtualCameraSink::VirtualCameraSink(engine::D3D12Context &context, const VideoEncoderSettings &settings)
    : ReadbackEncoder(context, settings, {})
{
    start();
}

VirtualCameraSink::~VirtualCameraSink()
{
    stop();
}

void VirtualCameraSink::open()
{
    m_mapping = shared_memory(vcam::kMappingName, vcam::kMappingBytes);
    if (!m_mapping)
        throw std::runtime_error("The virtual camera's memory could not be made.");
    m_view = static_cast<std::uint8_t *>(MapViewOfFile(m_mapping, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    if (!m_view)
        throw std::runtime_error("The virtual camera's memory could not be opened.");
    auto *header = reinterpret_cast<vcam::Header *>(m_view);
    if (header->magic == vcam::kMagic && header->tick != 0 && GetTickCount64() - header->tick < 2000)
        throw std::runtime_error("Another Flux Broadcaster sends to the virtual camera.");
    m_owner = true;
    header->width = m_settings.width;
    header->height = m_settings.height;
    header->fps = m_settings.fpsNum;
    header->frames = 0;
    header->tick = GetTickCount64();
    MemoryBarrier();
    header->magic = vcam::kMagic;
    set_number(L"width", m_settings.width);
    set_number(L"height", m_settings.height);
    set_number(L"fps", m_settings.fpsNum);
}

void VirtualCameraSink::encode(const Frame &frame)
{
    auto *header = reinterpret_cast<vcam::Header *>(m_view);
    const std::uint32_t width = m_settings.width, height = m_settings.height;
    std::uint8_t *out = m_view + vcam::kHeaderBytes + (header->frames % vcam::kSlots) * std::size_t(vcam::kSlotBytes);
    for (std::uint32_t y = 0; y < height; ++y)
        std::memcpy(out + std::size_t(y) * width, frame.planes.y + std::size_t(y) * frame.planes.pitch, width);
    out += std::size_t(width) * height;
    for (std::uint32_t y = 0; y < height / 2; ++y)
        std::memcpy(out + std::size_t(y) * width, frame.planes.uv + std::size_t(y) * frame.planes.pitch, width);
    MemoryBarrier();
    header->frames = header->frames + 1;
    header->tick = GetTickCount64();
}

void VirtualCameraSink::close()
{
    if (m_view) {
        auto *header = reinterpret_cast<vcam::Header *>(m_view);
        if (m_owner) /* not another Broadcaster's */
            header->tick = 0;
        UnmapViewOfFile(m_view);
    }
    if (m_mapping)
        CloseHandle(m_mapping);
    m_view = nullptr;
    m_mapping = nullptr;
}

} // namespace flux::broadcaster::media
