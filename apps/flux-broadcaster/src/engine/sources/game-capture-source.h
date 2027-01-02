#pragma once

/* Game capture, as OBS has it: a hook inside the game hands over each frame
 * it presents (Direct3D 9 to 12, OpenGL, Vulkan), which also gets games that
 * window and display capture miss.
 *
 * The hook, its injector and the offset programs are OBS Studio's signed
 * files (game-capture-protocol.h), shipped in a "game-capture" folder beside
 * the program; failing that, those of an installed OBS Studio are used.
 *
 * A thread of the source's own finds the game and looks after the hook; the
 * engine thread copies the newest frame into a texture of its own. */

#include "../d3d12/d3d11-bridge.h"
#include "source.h"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

/* The folder with OBS's capture programs; empty when there is none. */
std::wstring game_capture_files();

class GameCaptureSource final : public Source {
public:
    /* target: a window's title, or "" for whatever application is full
     * screen in front. compatible: the injection anti-cheat systems accept.
     * audio: the game's sound, by process loopback. */
    GameCaptureSource(D3D11Bridge &bridge, const std::string &target, bool compatible, bool audio, double fps);
    ~GameCaptureSource() override;

    SourceKind kind() const override { return SourceKind::GameCapture; }
    bool addToGraph(SourceFrameContext &frame, SourcePicture &picture) override;
    std::string status() const override;
    std::shared_ptr<media::AudioInput> audio() const override { return m_audio; }

private:
    static constexpr int kSlots = 3;
    struct Slot {
        D3D11Bridge::SharedTexture texture;
        std::uint32_t width = 0, height = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        std::uint64_t writtenValue = 0, readUntil = 0;
    };
    struct Hooked; /* the handles of one game */

    void run();
    bool begin(HWND window);
    /* One look at the game; false when the capture is over. m_mutex held. */
    bool tend();
    bool openData();
    void end();
    void say(const std::string &status);
    void copyFrame();
    bool ensureSlot(Slot &slot, std::uint32_t width, std::uint32_t height, DXGI_FORMAT format);

    D3D11Bridge &m_bridge;
    std::wstring m_target;
    bool m_compatible = true;
    std::uint64_t m_interval = 0;
    std::wstring m_files;
    std::shared_ptr<media::SwitchableInput> m_audio;

    std::thread m_thread;
    HANDLE m_stop = nullptr;

    mutable std::mutex m_mutex; /* the game, the slots and the status */
    std::unique_ptr<Hooked> m_game;
    std::string m_status = "Waiting for a game";
    std::array<Slot, kSlots> m_slots;
    std::vector<std::pair<D3D11Bridge::SharedTexture, std::uint64_t>> m_retired;
    int m_latest = -1;
    D3D11Bridge::SharedFence m_fence;
    std::uint64_t m_fenceValue = 0;
    std::uint64_t m_completed = 0; /* the engine's frame fence, last seen */
};

} // namespace flux::broadcaster::engine
