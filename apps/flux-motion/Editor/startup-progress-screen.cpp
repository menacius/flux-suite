#include "startup-progress-screen.h"

namespace fxm::editor {

StartupProgressScreen::StartupProgressScreen(const flux::brand::CardSpec &spec)
    : flux::brand::SplashScreen(spec)
{
    setProgress(0, QStringLiteral("Initializing application..."));
}

void StartupProgressScreen::bind(StartupProgress &progress)
{
    progress.setUpdateCallback(
        [this](const StartupProgressState &state) { updateProgress(state); });
}

void StartupProgressScreen::updateProgress(const StartupProgressState &state)
{
    if (state.determinate)
        setProgress(state.percent, state.task);
    else
        setIndeterminate(state.task);
}

} // namespace fxm::editor
