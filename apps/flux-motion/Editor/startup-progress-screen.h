#pragma once

#include "startup-progress.h"

#include "flux-brand-card.h"

namespace fxm::editor {

class StartupProgressScreen final : public flux::brand::SplashScreen {
public:
    explicit StartupProgressScreen(const flux::brand::CardSpec &spec);

    void bind(StartupProgress &progress);

private:
    void updateProgress(const StartupProgressState &state);
};

} // namespace fxm::editor
