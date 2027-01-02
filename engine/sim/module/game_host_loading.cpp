#include <engine/core/raii/scope_exit.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <utility>

namespace sim {

namespace internal {

struct ModuleStagingContext {
    const GameHost* host = nullptr;
    HostBridge bridge{};
    std::vector<PodBoundaryEvent> pending_pod_events{};
    ModuleStagingContext* prev = nullptr;
};

namespace {
thread_local ModuleStagingContext* t_staging_head = nullptr;
} // namespace

[[nodiscard]] HostBridge* ActiveStagingBridge(const GameHost* host) noexcept {
    for (auto* cur = t_staging_head; cur != nullptr; cur = cur->prev) {
        if (cur->host == host) return &cur->bridge;
    }
    return nullptr;
}

[[nodiscard]] bool BufferStagedPodEvent(const GameHost* host, PodBoundaryEvent&& ev) {
    for (auto* cur = t_staging_head; cur != nullptr; cur = cur->prev) {
        if (cur->host == host) {
            cur->pending_pod_events.push_back(std::move(ev));
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool IsStagingHost(const GameHost* host) noexcept {
    return ActiveStagingBridge(host) != nullptr;
}

void InitStagingBridge(ModuleStagingContext& ctx, const GameHost& host) {
    const auto& live = host.Runtime().Bridge();
    ctx.host = &host;
    ctx.bridge.width = live.width;
    ctx.bridge.height = live.height;
    ctx.bridge.quad_capacity = live.quad_capacity;
    ctx.bridge.next_retained_mesh_id = live.next_retained_mesh_id;
    ctx.bridge.texture_cache.max_entries = live.texture_cache.max_entries;
    ctx.bridge.texture_cache.max_bytes = live.texture_cache.max_bytes;
    ctx.bridge.palette_cache.max_entries = live.palette_cache.max_entries;
    ctx.bridge.palette_cache.max_bytes = live.palette_cache.max_bytes;
    ctx.bridge.frame.ui_replaced_screens_mask = live.frame.ui_replaced_screens_mask;
    ctx.bridge.frame.audio_mix_quality = live.frame.audio_mix_quality;
    ctx.bridge.frame.audio_sfx_ducking = live.frame.audio_sfx_ducking;
    ctx.bridge.active_locale = live.active_locale;
    ctx.prev = t_staging_head;
    t_staging_head = &ctx;
}

void PopStaging(ModuleStagingContext& ctx) noexcept {
    if (t_staging_head == &ctx) {
        t_staging_head = ctx.prev;
        ctx.prev = nullptr;
    }
}

void CommitStagingRender(HostBridge& staged, HostBridge& live) {
    if (!staged.frame.textures.empty()) {
        for (auto& tex : staged.frame.textures) {
            live.frame.textures.push_back(std::move(tex));
        }
        live.texture_cache.Reset();
    }
    if (!staged.frame.palettes.empty()) {
        for (auto& pal : staged.frame.palettes) {
            live.frame.palettes.push_back(std::move(pal));
        }
        live.palette_cache.Reset();
    }
    if (!staged.retained_meshes.empty()) {
        for (auto& [id, mesh] : staged.retained_meshes) {
            live.retained_meshes.insert_or_assign(id, std::move(mesh));
        }
        live.next_retained_mesh_id = std::max(live.next_retained_mesh_id, staged.next_retained_mesh_id);
    }
    if (staged.frame.camera.active) {
        live.frame.camera = staged.frame.camera;
    }
    live.frame.auras = staged.frame.auras;
    if (!staged.frame.vfx_cues.empty()) {
        live.frame.vfx_cues = std::move(staged.frame.vfx_cues);
    }
    if (!staged.frame.local_lights.empty()) {
        live.frame.local_lights = std::move(staged.frame.local_lights);
    }
    if (!staged.frame.shadow_casters.empty()) {
        live.frame.shadow_casters = std::move(staged.frame.shadow_casters);
    }
}

void CommitStagingAudioAndUi(HostBridge& staged, HostBridge& live) {
    for (auto& bank : staged.frame.audio_banks) live.frame.audio_banks.push_back(std::move(bank));
    for (auto& synth : staged.frame.audio_synths) live.frame.audio_synths.push_back(std::move(synth));
    for (auto& cmd : staged.frame.audio_commands) live.frame.audio_commands.push_back(cmd);
    live.frame.audio_mix_quality = staged.frame.audio_mix_quality;
    live.frame.audio_sfx_ducking = staged.frame.audio_sfx_ducking;
    for (auto& s : staged.frame.ui_commands.show_screens) live.frame.ui_commands.show_screens.push_back(std::move(s));
    for (auto& s : staged.frame.ui_commands.hide_screens) live.frame.ui_commands.hide_screens.push_back(std::move(s));
    for (auto& b : staged.frame.ui_commands.bindings) live.frame.ui_commands.bindings.push_back(std::move(b));
    for (auto& n : staged.frame.ui_commands.notifications) live.frame.ui_commands.notifications.push_back(std::move(n));
    for (auto& td : staged.frame.ui_commands.text_draws) {
        live.frame.ui_commands.text_draws.push_back(std::move(td));
    }
    const bool has_staged_hud = !staged.frame.active_mode.empty() || !staged.frame.status_banner.empty() ||
                                !staged.frame.location.empty() || !staged.frame.triangles.empty() ||
                                !staged.frame.labels.empty() || !staged.frame.counters.empty();
    if (has_staged_hud) {
        live.frame.triangles = std::move(staged.frame.triangles);
        live.frame.labels = std::move(staged.frame.labels);
        live.frame.counters = std::move(staged.frame.counters);
        live.frame.active_mode = std::move(staged.frame.active_mode);
        live.frame.status_banner = std::move(staged.frame.status_banner);
        live.frame.location = std::move(staged.frame.location);
        live.frame.position = staged.frame.position;
    } else if (!live.frame.ui_commands.text_draws.empty()) {
        for (const auto& td : live.frame.ui_commands.text_draws) live.frame.labels.push_back(td);
    }
}

void CommitStaging(ModuleStagingContext& ctx, SimRuntime& runtime) {
    CommitStagingRender(ctx.bridge, runtime.Bridge());
    CommitStagingAudioAndUi(ctx.bridge, runtime.Bridge());
    for (auto& ev : ctx.pending_pod_events) {
        runtime.EventsBus().Emit<PodBoundaryEvent>(std::move(ev));
    }
}

} // namespace internal

namespace {

[[nodiscard]] bool LogAndClose(platform::os::DynLib& lib, StrView message) {
    lib.Close();
    ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
    return false;
}

[[nodiscard]] bool ResolveModuleSymbol(platform::os::DynLib& lib, cstr entry_symbol,
                                       const contract::GameModuleContract*& mod_api, Str& used_symbol) {
    void* sym = lib.Symbol(entry_symbol);
    if (sym == nullptr) {
        return LogAndClose(lib, "game module entry symbol not found");
    }
    auto* fn = reinterpret_cast<contract::GameModuleEntryFn>(sym);
    mod_api = fn();
    if (!contract::ValidateGameModuleABI(mod_api)) {
        return LogAndClose(lib, "contract::GameModuleContract ABI validation failed");
    }
    used_symbol = entry_symbol;
    return true;
}

template <typename HandoverT>
[[nodiscard]] bool RestoreHandoverState(const contract::GameModuleContract* mod_api,
                                        const contract::HostServiceTable& services, bool is_reload,
                                        const HandoverT* handover) {
    if (!is_reload || handover == nullptr || !handover->present) {
        return true;
    }
    if (mod_api == nullptr || mod_api->deserialize_state == nullptr) {
        return false;
    }
    const contract::StateView view{handover->schema_version, 0u,
                                   handover->bytes.empty() ? nullptr : handover->bytes.data(), handover->bytes.size()};
    return mod_api->deserialize_state(&services, &view);
}

} // namespace

void GameHost::CleanupShadowFile() noexcept {
    if (!m_shadow_path.empty()) {
        platform::os::RemoveLibraryFile(m_shadow_path);
        m_shadow_path.clear();
    }
}

bool GameHost::OpenShadowModule(StrView resolved_source, cstr entry_symbol, u64 generation, ResolvedModule& out) {
    if (m_shadow_dir.empty()) {
        auto dir = platform::os::CreatePrivateTempDir("engine_hotreload_");
        if (!dir.has_value()) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create private shadow directory");
            return false;
        }
        m_shadow_dir = std::move(*dir);
    }

    // Each host has a private directory. A failed reload can retry the same generation.
    const Str shadow =
        platform::os::CopyLibraryToShadowDir(resolved_source, m_shadow_dir, generation, ++m_shadow_sequence);
    if (shadow.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create shadow copy for game module");
        return false;
    }

    if (!OpenShadowLibrary(shadow, resolved_source, entry_symbol, out)) {
        platform::os::RemoveLibraryFile(shadow);
        return false;
    }
    return true;
}

bool GameHost::OpenShadowLibrary(StrView shadow_path, StrView resolved_source, cstr entry_symbol, ResolvedModule& out,
                                 bool is_shadow) {
    platform::os::DynLib lib;
    if (!lib.Open(shadow_path)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to open shadow game module library");
        return false;
    }

    const contract::GameModuleContract* mod_api = nullptr;
    Str used_symbol;
    const cstr requested =
        (entry_symbol != nullptr && entry_symbol[0] != '\0') ? entry_symbol : ENGINE_GAME_MODULE_SYMBOL;
    if (!ResolveModuleSymbol(lib, requested, mod_api, used_symbol)) return false;

    out.lib = std::move(lib);
    out.shadow = is_shadow ? Str(shadow_path) : Str{};
    out.resolved_source = Str(resolved_source);
    out.entry_symbol = std::move(used_symbol);
    out.module_api = mod_api;
    return true;
}

bool GameHost::ActivateLoadedModule(ResolvedModule&& mod, Activation activation, const HandoverState* handover,
                                    ResolvedModule* previous) {
    const bool is_reload = activation != Activation::Load;
    m_dynlib = std::move(mod.lib);
    m_shadow_path = std::move(mod.shadow);
    m_source_path = std::move(mod.resolved_source);
    m_active_entry_symbol = std::move(mod.entry_symbol);
    m_game_module_api = mod.module_api;
    m_is_static = false;
    m_module_active = false;

    m_has_source_mtime = platform::os::QueryLibraryMtime(m_source_path, m_source_mtime);
    SyncActiveLocaleService();

    internal::ModuleStagingContext staging{};
    internal::InitStagingBridge(staging, *this);
    auto pop_staging = core::raii::MakeScopeExit([&staging] { internal::PopStaging(staging); });

    auto abort_activation = [&](StrView message, bool call_unload) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
        if (call_unload && m_game_module_api != nullptr && m_game_module_api->on_unload != nullptr) {
            m_game_module_api->on_unload(&m_services, false);
        }
        ClearModuleBindings();
        m_dynlib.Close();
        CleanupShadowFile();
        return false;
    };

    if (m_game_module_api->on_load != nullptr && !m_game_module_api->on_load(&m_services, is_reload)) {
        return abort_activation("game module on_load returned false", false);
    }

    if (!RestoreHandoverState(m_game_module_api, m_services, is_reload, handover)) {
        return abort_activation("game module deserialize_state returned false", true);
    }

    // Keep the previous image mapped through deserialization. Neither its code nor a candidate's
    // callbacks may survive a successful commit to the new generation.
    if (previous != nullptr) {
        previous->lib.Close();
        const auto& image = previous->shadow.empty() ? previous->resolved_source : previous->shadow;
        if (IsLibraryMapped(image)) return abort_activation("previous game module is still mapped", true);
    }
    internal::PopStaging(staging);
    internal::CommitStaging(staging, m_runtime);
    m_module_active = true;
    if (activation != Activation::Rollback) ++m_reload_generation;
    const Str loaded_id(ActiveGameId());
    ENGINE_LOG_CH_INFO(core::LogChannel::HotReload,
                       is_reload ? Str("reloaded game module: ") + loaded_id : Str("loaded game module: ") + loaded_id);
    m_runtime.EventsBus().Trigger<GameModuleLoadedEvent>(
        GameModuleLoadedEvent{loaded_id, m_reload_generation, is_reload});
    return true;
}

bool GameHost::LoadDynamic(StrView path_or_stem, cstr entry_symbol, bool shadow_copy) {
    if (m_runtime.Dispatching()) return false;
    if (IsLoaded()) Unload();

    const Str resolved = platform::os::ResolveModulePath(path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "game module path could not be resolved");
        return false;
    }

    ResolvedModule mod{};
    const bool opened = shadow_copy ? OpenShadowModule(resolved, entry_symbol, m_reload_generation + 1u, mod)
                                    : OpenShadowLibrary(resolved, resolved, entry_symbol, mod, false);
    if (!opened) return false;
    return ActivateLoadedModule(std::move(mod), Activation::Load, nullptr);
}

bool GameHost::LoadStatic(contract::GameModuleEntryFn get_module_fn) {
    if (m_runtime.Dispatching()) return false;
    if (IsLoaded()) Unload();
    if (get_module_fn == nullptr) return false;

    const contract::GameModuleContract* mod_api = get_module_fn();
    if (!contract::ValidateGameModuleABI(mod_api)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::Engine, "static contract::GameModuleContract ABI validation failed");
        return false;
    }

    m_dynlib.Close();
    m_shadow_path.clear();
    m_source_path.clear();
    m_active_entry_symbol.clear();
    m_has_source_mtime = false;
    m_game_module_api = mod_api;
    m_is_static = true;
    m_module_active = false;
    ++m_reload_generation;
    SyncActiveLocaleService();

    internal::ModuleStagingContext staging{};
    internal::InitStagingBridge(staging, *this);
    auto pop_staging = core::raii::MakeScopeExit([&staging] { internal::PopStaging(staging); });

    if (m_game_module_api->on_load != nullptr && !m_game_module_api->on_load(&m_services, false)) {
        ClearModuleBindings();
        m_is_static = false;
        return false;
    }
    internal::PopStaging(staging);
    internal::CommitStaging(staging, m_runtime);
    m_module_active = true;

    const Str loaded_id(ActiveGameId());
    m_runtime.EventsBus().Trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, m_reload_generation, false});
    return true;
}

void GameHost::Unload() {
    if (m_runtime.Dispatching()) return;
    if (!IsLoaded() && !m_dynlib.IsLoaded() && m_shadow_dir.empty()) return;

    (void)SuspendModule(nullptr);
    m_runtime.Bridge().frame.auras.count = 0u;

    m_dynlib.Close();
    CleanupShadowFile();
    if (!m_shadow_dir.empty()) {
        platform::os::RemovePrivateTempDir(m_shadow_dir);
        m_shadow_dir.clear();
    }
    m_source_path.clear();
    m_active_entry_symbol.clear();
    m_has_source_mtime = false;
    m_is_static = false;
}

} // namespace sim
