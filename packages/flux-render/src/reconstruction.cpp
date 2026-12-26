#include "reconstruction.h"

#include "flux-render/renderer.h"

#include <windows.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <list>
#include <mutex>

namespace flux::render {

HMODULE load_beside(const wchar_t *name)
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&load_beside), &self))
        return nullptr;
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size())));
    const std::filesystem::path file = std::filesystem::path(path).parent_path() / name;
    return LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}

const FluxReconstructionApi *dlss_api()
{
    static const FluxReconstructionApi *const api = []() -> const FluxReconstructionApi * {
        const HMODULE module = load_beside(FLUX_RECONSTRUCTION_MODULE);
        if (!module)
            return nullptr;
        const auto entry =
            reinterpret_cast<FluxReconstructionEntry>(GetProcAddress(module, FLUX_RECONSTRUCTION_ENTRY));
        return entry ? entry(FLUX_RECONSTRUCTION_ABI) : nullptr;
    }();
    return api;
}

bool Renderer::reconstructionInstalled()
{
    const FluxReconstructionApi *api = dlss_api();
    return api && api->installed(FLUX_RECONSTRUCTION_RAYS);
}

bool Renderer::upscalerInstalled(Upscaler upscaler)
{
    const FluxReconstructionApi *api = upscaler == Upscaler::Dlss  ? dlss_api()
                                       : upscaler == Upscaler::Fsr ? fsr_api()
                                                                   : nullptr;
    return api && api->installed(FLUX_RECONSTRUCTION_SCALE);
}

std::unique_ptr<Reconstruction> Reconstruction::start(const FluxReconstructionApi *api,
                                                      const FluxReconstructionDesc &desc, const char *name)
{
    if (!api || !api->installed(desc.kind))
        return nullptr;
    std::unique_ptr<Reconstruction> made(new Reconstruction());
    made->m_api = api;
    made->m_name = name;
    made->m_making =
        std::async(std::launch::async, [api, held = Microsoft::WRL::ComPtr<ID3D12Device>(desc.device), desc] {
            char error[256] = "";
            Made result;
            result.instance = api->create(&desc, error, sizeof(error));
            result.error = error;
            return result;
        });
    return made;
}

Reconstruction::~Reconstruction()
{
    if (!m_making.valid() && !m_instance)
        return;
    /* Making one takes seconds, also another view's, and the module does one
     * thing at a time: whoever draws does not wait for that. */
    static std::mutex mutex;
    static std::list<std::future<void>> leaving;
    std::lock_guard lock(mutex);
    leaving.remove_if([](const std::future<void> &f) {
        return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
    leaving.push_back(std::async(std::launch::async,
                                 [api = m_api, instance = m_instance, making = std::move(m_making)]() mutable {
                                     if (void *made = making.valid() ? making.get().instance : instance)
                                         api->destroy(made);
                                 }));
}

Reconstruction::State Reconstruction::state()
{
    if (m_making.valid()) {
        if (m_making.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return State::Making;
        const Made made = m_making.get();
        m_instance = made.instance;
        if (m_instance)
            std::fprintf(stderr, "Flux Render: %s is ready\n", m_name);
        else
            std::fprintf(stderr, "Flux Render: %s is not available: %s\n", m_name,
                         made.error.c_str());
    }
    return m_instance ? State::Ready : State::Failed;
}

bool Reconstruction::evaluate(ID3D12GraphicsCommandList *list, const FluxReconstructionFrame &frame)
{
    return m_instance && m_api->evaluate(m_instance, list, &frame) != 0;
}

} // namespace flux::render
