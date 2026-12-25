#include "dev_overlay.hpp"

#include <engine/client/platform.hpp>
#include <engine/client/renderer.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/utf8.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/world.hpp>

#include <filesystem>
#include <utility>

namespace client {

void DevOverlay::Initialize(DevOverlayContext ctx, Span<const Str> asset_dirs, StrView shader_dir,
                            bool attach_log_sink) {
    Shutdown();
    m_ctx = std::move(ctx);
    m_game_path.assign(m_ctx.game_path.data(), m_ctx.game_path.size());
    m_shader_dir.assign(shader_dir.data(), shader_dir.size());
    m_active = true;
    m_last_game_poll_ms = 0u;
    m_has_game_mtime = false;
    m_game_reloads = m_mod_reloads = m_asset_reloads = m_shader_reloads = 0u;

    constexpr u64 kWatchDebounceMs = 100u;
    if (attach_log_sink) m_console.AttachLogSink();
    for (const Str& dir : asset_dirs) {
        auto watcher = MakePollingFileWatcher(kWatchDebounceMs);
        if (watcher && watcher->WatchDirectory(dir)) m_asset_watchers.push_back(std::move(watcher));
    }
    if (!m_shader_dir.empty()) {
        auto watcher = MakePollingFileWatcher(kWatchDebounceMs);
        if (watcher && watcher->WatchDirectory(m_shader_dir)) m_shader_watcher = std::move(watcher);
    }
    RegisterCommands();
}

void DevOverlay::Shutdown() noexcept {
    m_console.DetachLogSink();
    m_asset_watchers.clear();
    m_shader_watcher.reset();
    m_active = false;
}

DevInspectorSnapshot DevOverlay::Snapshot() const noexcept {
    DevInspectorSnapshot snap{};
    snap.world = m_ctx.world;
    snap.assets = m_ctx.assets;
    snap.game_generation = m_ctx.host ? m_ctx.host->ReloadGeneration() : 0u;
    snap.game_path =
        m_ctx.host && !m_ctx.host->SourcePath().empty() ? StrView{m_ctx.host->SourcePath()} : StrView{m_game_path};
    snap.game_reloads = m_game_reloads;
    snap.mod_reloads = m_mod_reloads;
    snap.asset_reloads = m_asset_reloads;
    snap.shader_reloads = m_shader_reloads;
    snap.last_shader_error = m_ctx.renderer ? m_ctx.renderer->LastShaderError() : StrView{};
    snap.paused = m_ctx.paused != nullptr && *m_ctx.paused;
    snap.selected_entity = m_inspector.SelectedEntity();
    return snap;
}

void DevOverlay::ConsumeInput(sim::InputSnapshot& input) {
    if (!m_active) return;
    const bool toggle_overlay = (input.pressed_mask & InputKeyDevOverlay) != 0u;
    const bool toggle_console = (input.pressed_mask & InputKeyDevConsole) != 0u;
    input.held_mask &= ~(InputKeyDevOverlay | InputKeyDevConsole);
    input.pressed_mask &= ~(InputKeyDevOverlay | InputKeyDevConsole);
    if (toggle_overlay) m_inspector.CycleTab();
    if (toggle_console) m_console.Toggle();
    if (m_console.IsOpen()) {
        input = {};
    }
}

void DevOverlay::HandleTextAndKeys(StrView text, Span<const u32> scancodes) {
    if (!m_active || !m_console.IsOpen()) return;
    if (!text.empty()) m_console.AppendText(text);
    for (const u32 sc : scancodes) {
        m_console.HandleScancode(sc);
    }
}

Str DevOverlay::ExecuteCommand(StrView command_line) {
    if (!m_active) return "dev mode not active";
    return m_console.Execute(command_line);
}

bool DevOverlay::ReloadShaders() {
    if (!m_ctx.renderer) {
        m_inspector.RecordReloadEvent("shaders", false, "no renderer");
        return false;
    }
    const cstr dir = m_shader_dir.empty() ? nullptr : m_shader_dir.c_str();
    const bool ok = m_ctx.renderer->ReloadShaders(dir);
    if (ok) {
        ++m_shader_reloads;
        m_inspector.RecordReloadEvent("shaders", true, "reloaded");
    } else {
        m_inspector.RecordReloadEvent("shaders", false, m_ctx.renderer->LastShaderError());
    }
    return ok;
}

usize DevOverlay::ReloadAssets(StrView path) {
    if (!m_ctx.assets) {
        m_inspector.RecordReloadEvent("assets", false, "no asset store");
        return 0u;
    }
    const usize count = path.empty() ? m_ctx.assets->InvalidateAll() : m_ctx.assets->InvalidatePath(path);
    if (count > 0u) {
        m_asset_reloads += static_cast<u64>(count);
        m_inspector.RecordReloadEvent("assets", true,
                                      (path.empty() ? Str{"all"} : Str(path)) + " (" + std::to_string(count) + ")");
    }
    return count;
}

bool DevOverlay::ReloadGame() {
    if (!m_ctx.host) {
        m_inspector.RecordReloadEvent("game", false, "no game host");
        return false;
    }
    const auto* module = m_ctx.host->ModuleApi();
    if (module && (module->flags & contract::kModuleFlagHotReloadable) == 0u) {
        m_inspector.RecordReloadEvent("game", false, "module not hot-reloadable");
        return false;
    }
    if (m_ctx.before_game_reload) m_ctx.before_game_reload();
    const StrView target = m_game_path.empty() ? StrView{m_ctx.host->SourcePath()} : StrView{m_game_path};
    const bool ok = m_ctx.host->ReloadDynamic(target);
    NoteGameReload(ok, ok ? "manual reload" : "reload rejected");
    return ok;
}

void DevOverlay::ReloadMods() {
    if (m_ctx.trigger_mod_reload) m_ctx.trigger_mod_reload();
    NoteModReload();
}

void DevOverlay::NoteModReload() {
    ++m_mod_reloads;
    m_inspector.RecordReloadEvent("mods", true, "reloaded");
}

void DevOverlay::NoteGameReload(bool ok, StrView detail) {
    if (ok) ++m_game_reloads;
    m_inspector.RecordReloadEvent("game", ok, detail);
}

void DevOverlay::PollAssetWatchers() {
    for (auto& watcher : m_asset_watchers) {
        const auto changes = watcher->PollChanges();
        for (const auto& ev : changes) {
            (void)ReloadAssets(ev.path);
        }
    }
}

void DevOverlay::PollShaderWatcher() {
    if (!m_shader_watcher) return;
    if (!m_shader_watcher->PollChanges().empty()) {
        (void)ReloadShaders();
    }
}

void DevOverlay::PollGameWatcher(u64 now_ms) {
    if (!m_ctx.host || m_ctx.host->SourcePath().empty()) return;
    if (now_ms >= m_last_game_poll_ms && (now_ms - m_last_game_poll_ms) < kGamePollIntervalMs) return;
    m_last_game_poll_ms = now_ms;
    const auto* module = m_ctx.host->ModuleApi();
    if (module && (module->flags & contract::kModuleFlagHotReloadable) == 0u) return;

    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(core::PathFromUtf8(m_ctx.host->SourcePath()), ec);
    if (ec) return;
    const i64 ticks = static_cast<i64>(mtime.time_since_epoch().count());
    if (!m_has_game_mtime) {
        m_has_game_mtime = true;
        m_last_seen_game_mtime = ticks;
        return;
    }
    if (ticks == m_last_seen_game_mtime) return;
    m_last_seen_game_mtime = ticks;

    if (m_ctx.before_game_reload) m_ctx.before_game_reload();
    const u64 prev_gen = m_ctx.host->ReloadGeneration();
    const bool ok = m_ctx.host->PollHotReload();
    if (ok || m_ctx.host->ReloadGeneration() != prev_gen) {
        NoteGameReload(true, "gen=" + std::to_string(m_ctx.host->ReloadGeneration()));
    } else {
        NoteGameReload(false, "hot reload rejected");
    }
}

void DevOverlay::PollWatchers(u64 now_ms) {
    if (!m_active) return;
    PollAssetWatchers();
    PollShaderWatcher();
    PollGameWatcher(now_ms);
}

void DevOverlay::RecordFrame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept {
    if (!m_active) return;
    m_inspector.RecordFrame(frame_ms, sim_ticks, frame.quads.size(), frame.triangles.size(), frame.labels.size(),
                            frame.images.size());
}

void DevOverlay::Draw(sim::RenderFrameOutput& frame, u32 width, u32 height) {
    if (!m_active) return;
    if (m_inspector.IsOpen()) m_inspector.Draw(frame, Snapshot(), width, height);
    if (m_console.IsOpen()) m_console.Draw(frame, width, height);
}

void DevOverlay::Reclaim(sim::RenderFrameOutput& frame) noexcept {
    m_console.Reclaim(frame);
    m_inspector.Reclaim(frame);
}

} // namespace client
