#pragma once

// Host coordinator connecting DevInspector, DevConsole, hot-reload watchers, and Renderer.

#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include "renderer.hpp"

#include <functional>
#include <memory>
#include <vector>

namespace engine::client::app {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct DevOverlayContext {
    sim::SimWorld* world = nullptr;
    core::AssetStore* assets = nullptr;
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

    void initialize(DevOverlayContext ctx, Span<const Str> asset_dirs, StrView shader_dir, bool attach_log_sink = true);
    void shutdown() noexcept;

    [[nodiscard]] bool is_active() const noexcept { return active_; }
    [[nodiscard]] bool console_open() const noexcept { return console_.is_open(); }
    [[nodiscard]] bool inspector_open() const noexcept { return inspector_.is_open(); }
    [[nodiscard]] u64 total_reloads() const noexcept {
        return game_reloads_ + mod_reloads_ + asset_reloads_ + shader_reloads_;
    }

    [[nodiscard]] DevInspector& inspector() noexcept { return inspector_; }
    [[nodiscard]] const DevInspector& inspector() const noexcept { return inspector_; }
    [[nodiscard]] DevConsole& console() noexcept { return console_; }
    [[nodiscard]] const DevConsole& console() const noexcept { return console_; }

    // Handles F11 inspector tab cycling and Grave console toggle; consumes gameplay input while console is open.
    void consume_input(sim::InputSnapshot& input);
    void handle_text_and_keys(StrView text, Span<const u32> scancodes);
    Str execute_command(StrView command_line);

    [[nodiscard]] bool reload_shaders();
    [[nodiscard]] usize reload_assets(StrView path = {});
    [[nodiscard]] bool reload_game();
    void reload_mods();
    void note_mod_reload();
    void note_game_reload(bool ok, StrView detail = {});

    void poll_watchers(u64 now_ms);
    void record_frame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept;
    void draw(sim::RenderFrameOutput& frame, u32 width, u32 height);
    void reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    void register_commands();
    [[nodiscard]] DevInspectorSnapshot snapshot() const noexcept;
    Str handle_inspect_command(StrView args);
    Str handle_reload_command(StrView args);
    Str handle_entities_command(StrView args);
    Str handle_entity_command(StrView args);
    Str handle_step_command(StrView args) const;
    Str handle_status_command();
    void poll_asset_watchers();
    void poll_shader_watcher();
    void poll_game_watcher(u64 now_ms);

    DevOverlayContext ctx_{};
    DevInspector inspector_{};
    DevConsole console_{};
    std::vector<std::unique_ptr<core::IFileWatcher>> asset_watchers_;
    std::unique_ptr<core::IFileWatcher> shader_watcher_;
    Str game_path_;
    Str shader_dir_;
    u64 last_game_poll_ms_ = 0u;
    i64 last_seen_game_mtime_ = 0;
    bool has_game_mtime_ = false;
    u64 game_reloads_ = 0u;
    u64 mod_reloads_ = 0u;
    u64 asset_reloads_ = 0u;
    u64 shader_reloads_ = 0u;
    bool active_ = false;
};

} // namespace engine::client::app
