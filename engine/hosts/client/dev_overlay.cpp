#include "dev_overlay.hpp"

#include <foundation/paths/utf8.hpp>

#include <cstdlib>
#include <filesystem>
#include <utility>

namespace engine::client::app {

namespace {

[[nodiscard]] bool parse_u32_arg(StrView text, u32& out) noexcept {
    if (text.empty()) return false;
    u64 value = 0u;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        value = value * 10u + static_cast<u64>(ch - '0');
        if (value > 1'000'000u) return false;
    }
    out = static_cast<u32>(value);
    return true;
}

} // namespace

void DevOverlay::initialize(DevOverlayContext ctx, Span<const Str> asset_dirs, StrView shader_dir,
                            bool attach_log_sink) {
    shutdown();
    ctx_ = std::move(ctx);
    game_path_.assign(ctx_.game_path.data(), ctx_.game_path.size());
    shader_dir_.assign(shader_dir.data(), shader_dir.size());
    active_ = true;
    last_game_poll_ms_ = 0u;
    has_game_mtime_ = false;
    game_reloads_ = mod_reloads_ = asset_reloads_ = shader_reloads_ = 0u;

    if (attach_log_sink) console_.attach_log_sink();
    for (const Str& dir : asset_dirs) {
        auto watcher = make_polling_file_watcher(100u);
        if (watcher && watcher->watch_directory(dir)) asset_watchers_.push_back(std::move(watcher));
    }
    if (!shader_dir_.empty()) {
        auto watcher = make_polling_file_watcher(100u);
        if (watcher && watcher->watch_directory(shader_dir_)) shader_watcher_ = std::move(watcher);
    }
    register_commands();
}

void DevOverlay::shutdown() noexcept {
    console_.detach_log_sink();
    asset_watchers_.clear();
    shader_watcher_.reset();
    active_ = false;
}

DevInspectorSnapshot DevOverlay::snapshot() const noexcept {
    DevInspectorSnapshot snap{};
    snap.world = ctx_.world;
    snap.assets = ctx_.assets;
    snap.game_generation = ctx_.host ? ctx_.host->reload_generation() : 0u;
    snap.game_path =
        ctx_.host && !ctx_.host->source_path().empty() ? StrView{ctx_.host->source_path()} : StrView{game_path_};
    snap.game_reloads = game_reloads_;
    snap.mod_reloads = mod_reloads_;
    snap.asset_reloads = asset_reloads_;
    snap.shader_reloads = shader_reloads_;
    snap.last_shader_error = ctx_.renderer ? ctx_.renderer->last_shader_error() : StrView{};
    snap.paused = ctx_.paused != nullptr && *ctx_.paused;
    snap.selected_entity = inspector_.selected_entity();
    return snap;
}

void DevOverlay::consume_input(sim::InputSnapshot& input) {
    if (!active_) return;
    const bool toggle_overlay = (input.pressed_mask & InputKeyDevOverlay) != 0u;
    const bool toggle_console = (input.pressed_mask & InputKeyDevConsole) != 0u;
    input.held_mask &= ~(InputKeyDevOverlay | InputKeyDevConsole);
    input.pressed_mask &= ~(InputKeyDevOverlay | InputKeyDevConsole);
    if (toggle_overlay) inspector_.cycle_tab();
    if (toggle_console) console_.toggle();
    if (console_.is_open()) {
        input = {};
    }
}

void DevOverlay::handle_text_and_keys(StrView text, Span<const u32> scancodes) {
    if (!active_ || !console_.is_open()) return;
    if (!text.empty()) console_.append_text(text);
    for (const u32 sc : scancodes) {
        console_.handle_scancode(sc);
    }
}

Str DevOverlay::execute_command(StrView command_line) {
    if (!active_) return "dev mode not active";
    return console_.execute(command_line);
}

bool DevOverlay::reload_shaders() {
    if (!ctx_.renderer) {
        inspector_.record_reload_event("shaders", false, "no renderer");
        return false;
    }
    const cstr dir = shader_dir_.empty() ? nullptr : shader_dir_.c_str();
    const bool ok = ctx_.renderer->reload_shaders(dir);
    if (ok) {
        ++shader_reloads_;
        inspector_.record_reload_event("shaders", true, "reloaded");
    } else {
        inspector_.record_reload_event("shaders", false, ctx_.renderer->last_shader_error());
    }
    return ok;
}

usize DevOverlay::reload_assets(StrView path) {
    if (!ctx_.assets) {
        inspector_.record_reload_event("assets", false, "no asset store");
        return 0u;
    }
    const usize count = path.empty() ? ctx_.assets->invalidate_all() : ctx_.assets->invalidate_path(path);
    if (count > 0u) {
        asset_reloads_ += static_cast<u64>(count);
        inspector_.record_reload_event("assets", true,
                                       (path.empty() ? Str{"all"} : Str(path)) + " (" + std::to_string(count) + ")");
    }
    return count;
}

bool DevOverlay::reload_game() {
    if (!ctx_.host) {
        inspector_.record_reload_event("game", false, "no game host");
        return false;
    }
    const auto* module = ctx_.host->game_module_api();
    if (module && (module->flags & ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE) == 0u) {
        inspector_.record_reload_event("game", false, "module not hot-reloadable");
        return false;
    }
    if (ctx_.before_game_reload) ctx_.before_game_reload();
    const StrView target = game_path_.empty() ? StrView{ctx_.host->source_path()} : StrView{game_path_};
    const bool ok = ctx_.host->reload_dynamic(target);
    note_game_reload(ok, ok ? "manual reload" : "reload rejected");
    return ok;
}

void DevOverlay::reload_mods() {
    if (ctx_.trigger_mod_reload) ctx_.trigger_mod_reload();
    note_mod_reload();
}

void DevOverlay::note_mod_reload() {
    ++mod_reloads_;
    inspector_.record_reload_event("mods", true, "reloaded");
}

void DevOverlay::note_game_reload(bool ok, StrView detail) {
    if (ok) ++game_reloads_;
    inspector_.record_reload_event("game", ok, detail);
}

void DevOverlay::poll_asset_watchers() {
    for (auto& watcher : asset_watchers_) {
        const auto changes = watcher->poll_changes();
        for (const auto& ev : changes) {
            (void)reload_assets(ev.path);
        }
    }
}

void DevOverlay::poll_shader_watcher() {
    if (!shader_watcher_) return;
    if (!shader_watcher_->poll_changes().empty()) {
        (void)reload_shaders();
    }
}

void DevOverlay::poll_game_watcher(u64 now_ms) {
    if (!ctx_.host || ctx_.host->source_path().empty()) return;
    if (now_ms >= last_game_poll_ms_ && (now_ms - last_game_poll_ms_) < kGamePollIntervalMs) return;
    last_game_poll_ms_ = now_ms;
    const auto* module = ctx_.host->game_module_api();
    if (module && (module->flags & ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE) == 0u) return;

    std::error_code ec;
    const auto mtime =
        std::filesystem::last_write_time(foundation::paths::path_from_utf8(ctx_.host->source_path()), ec);
    if (ec) return;
    const i64 ticks = static_cast<i64>(mtime.time_since_epoch().count());
    if (!has_game_mtime_) {
        has_game_mtime_ = true;
        last_seen_game_mtime_ = ticks;
        return;
    }
    if (ticks == last_seen_game_mtime_) return;
    last_seen_game_mtime_ = ticks;

    if (ctx_.before_game_reload) ctx_.before_game_reload();
    const u64 prev_gen = ctx_.host->reload_generation();
    const bool ok = ctx_.host->poll_hot_reload();
    if (ok || ctx_.host->reload_generation() != prev_gen) {
        note_game_reload(true, "gen=" + std::to_string(ctx_.host->reload_generation()));
    } else {
        note_game_reload(false, "hot reload rejected");
    }
}

void DevOverlay::poll_watchers(u64 now_ms) {
    if (!active_) return;
    poll_asset_watchers();
    poll_shader_watcher();
    poll_game_watcher(now_ms);
}

void DevOverlay::record_frame(f64 frame_ms, u32 sim_ticks, const sim::RenderFrameOutput& frame) noexcept {
    if (!active_) return;
    inspector_.record_frame(frame_ms, sim_ticks, frame.quads.size(), frame.triangles.size(), frame.labels.size(),
                            frame.images.size());
}

void DevOverlay::draw(sim::RenderFrameOutput& frame, u32 width, u32 height) {
    if (!active_) return;
    if (inspector_.is_open()) inspector_.draw(frame, snapshot(), width, height);
    if (console_.is_open()) console_.draw(frame, width, height);
}

void DevOverlay::reclaim(sim::RenderFrameOutput& frame) noexcept {
    console_.reclaim(frame);
    inspector_.reclaim(frame);
}

Str DevOverlay::handle_status_command() {
    const DevFrameStats fs = inspector_.frame_stats();
    const bool paused = ctx_.paused != nullptr && *ctx_.paused;
    return Str{"tab="} + Str(dev_inspector_tab_name(inspector_.tab())) + (paused ? " paused" : " live") +
           " fps=" + std::to_string(static_cast<u32>(fs.fps)) + " " + DevInspector::format_reload_summary(snapshot());
}

Str DevOverlay::handle_inspect_command(StrView args) {
    if (args.empty()) {
        inspector_.cycle_tab();
        return "inspector tab: " + Str(dev_inspector_tab_name(inspector_.tab()));
    }
    const auto parsed = parse_dev_inspector_tab(args);
    if (!parsed) return "usage: inspect [summary|frame|memory|entities|reload|off]";
    inspector_.set_tab(*parsed);
    return "inspector tab: " + Str(dev_inspector_tab_name(inspector_.tab()));
}

Str DevOverlay::handle_reload_command(StrView args) {
    if (args.empty() || args == "all") {
        const bool sh = reload_shaders();
        const usize as = reload_assets();
        reload_mods();
        const bool gm = reload_game();
        return "reload all: game=" + Str(gm ? "ok" : "skip/fail") + " shaders=" + Str(sh ? "ok" : "fail") +
               " assets=" + std::to_string(as);
    }
    if (args == "shaders") {
        if (reload_shaders()) return "shaders reloaded";
        const StrView err = ctx_.renderer ? ctx_.renderer->last_shader_error() : StrView{"no renderer"};
        return "shader reload failed: " + Str(err);
    }
    if (args == "assets") return "assets invalidated: " + std::to_string(reload_assets());
    if (args == "mods") {
        reload_mods();
        return "mods reload triggered";
    }
    if (args == "game") return reload_game() ? "game module reloaded" : "game module reload failed/skipped";
    return "usage: reload [game|mods|assets|shaders|all]";
}

Str DevOverlay::handle_entities_command(StrView args) {
    u32 limit = 8u;
    if (!args.empty() && !parse_u32_arg(args, limit)) return "usage: entities [limit]";
    return DevInspector::format_entities_summary(snapshot(), limit);
}

Str DevOverlay::handle_entity_command(StrView args) {
    u32 id = 0u;
    if (!parse_u32_arg(args, id)) return "usage: entity <id>";
    inspector_.set_selected_entity(id);
    return DevInspector::format_entity_detail(snapshot(), id);
}

Str DevOverlay::handle_step_command(StrView args) const {
    u32 count = 1u;
    if (!args.empty() && (!parse_u32_arg(args, count) || count == 0u || count > 3600u)) {
        return "usage: step [1..3600]";
    }
    if (ctx_.paused) *ctx_.paused = true;
    if (ctx_.request_step_frames) ctx_.request_step_frames(count);
    return "step " + std::to_string(count);
}

void DevOverlay::register_commands() {
    console_.register_command("status", "Show inspector, timing, and reload counters",
                              [this](StrView) { return handle_status_command(); });
    console_.register_command("memory", "Show arena, TLSF, and asset memory telemetry",
                              [this](StrView) { return DevInspector::format_memory_summary(snapshot()); });
    console_.register_command("entities", "Show live entity and schema counts",
                              [this](StrView args) { return handle_entities_command(args); });
    console_.register_command("entity", "Inspect dynamic components on entity <id>",
                              [this](StrView args) { return handle_entity_command(args); });
    console_.register_command("inspect", "Switch inspector tab",
                              [this](StrView args) { return handle_inspect_command(args); });
    console_.register_command("reload", "Hot-reload game, mods, assets, shaders, or all",
                              [this](StrView args) { return handle_reload_command(args); });
    console_.register_command("pause", "Pause simulation", [this](StrView) {
        if (ctx_.paused) *ctx_.paused = true;
        return Str{"paused"};
    });
    console_.register_command("resume", "Resume simulation", [this](StrView) {
        if (ctx_.paused) *ctx_.paused = false;
        return Str{"resumed"};
    });
    console_.register_command("step", "Pause and step N simulation ticks",
                              [this](StrView args) { return handle_step_command(args); });
    console_.register_command("quit", "Request clean client shutdown", [this](StrView) {
        if (ctx_.request_quit) *ctx_.request_quit = true;
        return Str{"quitting"};
    });
}

} // namespace engine::client::app
