#pragma once

/* Loads the external denoisers and upscalers there are, and makes them ready
 * beside the drawing. */

#include "flux-render/reconstruction-abi.h"

#include <windows.h>

#include <future>
#include <memory>
#include <string>

namespace flux::render {

/* A DLL in the folder of the program or plugin this code is part of. */
HMODULE load_beside(const wchar_t *name);

const FluxReconstructionApi *dlss_api(); /* null without the module */
const FluxReconstructionApi *fsr_api();  /* null where built without it */

class Reconstruction {
public:
    /* Starts making one; null where its files are missing. `name` is for the log. */
    static std::unique_ptr<Reconstruction> start(const FluxReconstructionApi *api, const FluxReconstructionDesc &desc,
                                                 const char *name);
    /* The GPU must be done with it. */
    ~Reconstruction();

    enum class State { Making, Ready, Failed };
    State state();

    bool evaluate(ID3D12GraphicsCommandList *list, const FluxReconstructionFrame &frame);

private:
    Reconstruction() = default;
    struct Made {
        void *instance = nullptr;
        std::string error;
    };
    const FluxReconstructionApi *m_api = nullptr;
    const char *m_name = "";
    std::future<Made> m_making;
    void *m_instance = nullptr;
};

} // namespace flux::render
