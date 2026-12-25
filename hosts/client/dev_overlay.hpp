#pragma once

// Host coordinator connecting DevInspector, DevConsole, hot-reload watchers, and Renderer.

#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/core/strings.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace core {
class AssetSystem;
} // namespace core
namespace io {
class IFileWatcher;
} // namespace io
namespace sim {
class GameHost;
class SimWorld;
struct InputSnapshot;
struct RenderFrameOutput;
} // namespace sim

namespace client {

class Renderer;

using core::AssetSystem;
using core::f64;
using core::i64;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;

struct DevOverlayContext {
    sim::SimWorld* world = nullptr;
    core::AssetSystem* assets = nullptr;
    sim::GameHost* host = nullptr;
    Renderer* renderer = nullptr;
    StrView game_path{};
    StrView shader_dir{};
    bool* paused = nullptr;
    bool* request_quit = nullptr;
    std::function<void()> before_game_reload;
    std::function<void()> trigger_mod_reload;
    std::function<void(u32)> request_step_frames;
};

class DevOverlay {
public:
    static constexpr u64 kGamePollIntervalMs = 150u;

    DevOverlay() = default;

    void Initialize(DevOverlayContext ctx, Span<const Str> asset_dirs, StrView shader_dir, bool attach_log_sink = true);
    void Shutdown() noexcept;

    [[nodiscard]] bool IsActive() const noexcept { return m_active; }
    [[nodiscard]] bool ConsoleOpen() const noexcept { return m_console.IsOpen(); }
    [[nodiscard]] bool InspectorOpen() const noexcept { return m_inspector.IsOpen(); }
    [[nodiscard]] u64 TotalReloads() const noexcept {
        return m_game_reloads + m_mod_reloads + m_asset_reloads + m_shader_reloads;
    }
    [[nodiscard]] u64 GameReloads() const noexcept { return m_game_reloads; }
    [[nodiscard]] u64 ModReloads() const noexcept { return m_mod_reloads; }
    [[nodiscard]] u64 AssetReloads() const noexcept { return m_asset_reloads; }
    [[nodiscard]] u64 ShaderReloads() const noexcept { return m_shader_reloads; }

    [[nodiscard]] DevInspector& Inspector() noexcept { return m_inspector; }
    [[nodiscard]] const DevInspector& Inspector() const noexcept { return m_inspector; }
    [[nodiscard]] DevConsole& Console() noexcept { return m_console; }
    [[nodiscard]] const DevConsole& Console() const noexcept { return m_console; }

    // Handles F11 inspector tab cycling and Grave console toggle; consumes gameplay input while console is open.
    void ConsumeInput(sim::InputSnapshot& input);
    void HandleTextAndKeys(StrView text, Span<const u32> scancodes);
    Str ExecuteCommand(StrView command_line);

    [[nodiscard]] bool ReloadShaders();
    [[nodiscard]] usize ReloadAssets(StrView path = {});
    [[nodiscard]] bool ReloadGame();
    void ReloadMods();
    void NoteModReload();
    void NoteGameReload(bool ok, StrView detail = {});

    void PollWatchers(u64 now_ms);
    void RecordFrame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept;
    void Draw(sim::RenderFrameOutput& frame, u32 width, u32 height);
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    void RegisterCommands();
    [[nodiscard]] DevInspectorSnapshot Snapshot() const noexcept;
    Str HandleInspectCommand(StrView args);
    Str HandleReloadCommand(StrView args);
    Str HandleEntitiesCommand(StrView args);
    Str HandleEntityCommand(StrView args);
    Str HandleStepCommand(StrView args) const;
    Str HandleStatusCommand();
    void PollAssetWatchers();
    void PollShaderWatcher();
    void PollGameWatcher(u64 now_ms);

    DevOverlayContext m_ctx{};
    DevInspector m_inspector{};
    DevConsole m_console{};
    std::vector<std::unique_ptr<io::IFileWatcher>> m_asset_watchers;
    std::unique_ptr<io::IFileWatcher> m_shader_watcher;
    Str m_game_path;
    Str m_shader_dir;
    u64 m_last_game_poll_ms = 0u;
    i64 m_last_seen_game_mtime = 0;
    bool m_has_game_mtime = false;
    u64 m_game_reloads = 0u;
    u64 m_mod_reloads = 0u;
    u64 m_asset_reloads = 0u;
    u64 m_shader_reloads = 0u;
    bool m_active = false;
};

} // namespace client
