#include <engine/sim/game_host.hpp>

#include <utility>

#ifndef ENGINE_GAME_PRODUCT_LEGACY_SYMBOL
  #define ENGINE_GAME_PRODUCT_LEGACY_SYMBOL ""
#endif

namespace sim {

namespace {

[[nodiscard]] bool IsModuleSymbol(StrView sym) noexcept {
    return sym == ENGINE_GAME_MODULE_SYMBOL;
}

[[nodiscard]] bool LogAndClose(core::DynLib& lib, StrView message) {
    lib.Close();
    ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
    return false;
}

[[nodiscard]] bool ResolveExplicitSymbol(core::DynLib& lib, cstr entry_symbol,
                                         const contract::GameModuleContract*& mod_api, const GameApi*& leg_api,
                                         Str& used_symbol) {
    void* sym = lib.Symbol(entry_symbol);
    if (sym == nullptr) {
        return LogAndClose(lib, "requested game module entry symbol not found");
    }
    used_symbol = entry_symbol;
    if (IsModuleSymbol(entry_symbol)) {
        auto* fn = reinterpret_cast<contract::GameModuleEntryFn>(sym);
        mod_api = fn();
        if (!contract::ValidateGameModuleABI(mod_api)) {
            return LogAndClose(lib, "contract::GameModuleContract ABI validation failed");
        }
        return true;
    }
    auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
    leg_api = fn();
    if (!engine_validate_legacy_game_abi(leg_api)) {
        return LogAndClose(lib, "GameApi ABI validation failed");
    }
    return true;
}

[[nodiscard]] bool ResolveAutoSymbol(core::DynLib& lib, const contract::GameModuleContract*& mod_api,
                                     const GameApi*& leg_api, Str& used_symbol) {
    // Auto-negotiate: prefer flat C ABI GameModuleApi, fall back cleanly to legacy GameApi.
    if (void* sym = lib.Symbol(ENGINE_GAME_MODULE_SYMBOL)) {
        auto* fn = reinterpret_cast<contract::GameModuleEntryFn>(sym);
        mod_api = fn();
        if (!contract::ValidateGameModuleABI(mod_api)) {
            return LogAndClose(lib, "contract::GameModuleContract ABI validation failed");
        }
        used_symbol = ENGINE_GAME_MODULE_SYMBOL;
        return true;
    }

    const cstr legacy_candidates[] = {ENGINE_GAME_PRODUCT_LEGACY_SYMBOL, "engine_game_get_api"};
    for (const cstr candidate : legacy_candidates) {
        if (candidate[0] == '\0') continue;
        void* sym = lib.Symbol(candidate);
        if (sym == nullptr) continue;
        auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
        leg_api = fn();
        if (!engine_validate_legacy_game_abi(leg_api)) {
            return LogAndClose(lib, "GameApi ABI validation failed");
        }
        used_symbol = candidate;
        return true;
    }

    return LogAndClose(lib, "no valid game module entry point exported");
}

[[nodiscard]] bool InvokeModuleOnLoad(const contract::GameModuleContract* mod_api,
                                      const contract::HostServiceTable& services, const GameApi* legacy_api,
                                      const EngineApi& api, bool is_reload) {
    if (mod_api != nullptr) {
        return mod_api->on_load == nullptr || mod_api->on_load(&services, is_reload);
    }
    if (legacy_api != nullptr && legacy_api->on_load != nullptr) {
        return legacy_api->on_load(&api, is_reload);
    }
    return true;
}

template <typename HandoverT>
[[nodiscard]] bool RestoreHandoverState(const contract::GameModuleContract* mod_api,
                                        const contract::HostServiceTable& services, bool is_reload,
                                        const HandoverT* handover) {
    if (!is_reload || handover == nullptr || !handover->present || mod_api == nullptr ||
        mod_api->deserialize_state == nullptr) {
        return true;
    }
    const contract::StateView view{handover->schema_version, 0u,
                                   handover->bytes.empty() ? nullptr : handover->bytes.data(), handover->bytes.size()};
    return mod_api->deserialize_state(&services, &view);
}

} // namespace

void GameHost::CleanupShadowFile() noexcept {
    if (!m_shadow_path.empty()) {
        core::RemoveLibraryFile(m_shadow_path);
        m_shadow_path.clear();
    }
}

bool GameHost::OpenShadowModule(StrView resolved_source, cstr entry_symbol, u64 generation, ResolvedModule& out) {
    if (m_shadow_dir.empty()) {
        auto dir = core::CreatePrivateTempDir("engine_hotreload_");
        if (!dir.has_value()) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create private shadow directory");
            return false;
        }
        m_shadow_dir = std::move(*dir);
    }

    // Each host has a private directory. A failed reload can retry the same generation.
    const Str shadow = core::CopyLibraryToShadowDir(resolved_source, m_shadow_dir, generation, ++m_shadow_sequence);
    if (shadow.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create shadow copy for game module");
        return false;
    }

    if (!OpenShadowLibrary(shadow, resolved_source, entry_symbol, out)) {
        core::RemoveLibraryFile(shadow);
        return false;
    }
    return true;
}

bool GameHost::OpenShadowLibrary(StrView shadow_path, StrView resolved_source, cstr entry_symbol, ResolvedModule& out) {
    core::DynLib lib;
    if (!lib.Open(shadow_path)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to open shadow game module library");
        return false;
    }

    const contract::GameModuleContract* mod_api = nullptr;
    const GameApi* leg_api = nullptr;
    Str used_symbol;
    const bool has_explicit = entry_symbol != nullptr && entry_symbol[0] != '\0';
    const bool resolved = has_explicit ? ResolveExplicitSymbol(lib, entry_symbol, mod_api, leg_api, used_symbol)
                                       : ResolveAutoSymbol(lib, mod_api, leg_api, used_symbol);
    if (!resolved) return false;

    out.lib = std::move(lib);
    out.shadow = Str(shadow_path);
    out.resolved_source = Str(resolved_source);
    out.entry_symbol = std::move(used_symbol);
    out.module_api = mod_api;
    out.legacy_api = leg_api;
    return true;
}

bool GameHost::ActivateLoadedModule(ResolvedModule&& mod, Activation activation,
                                    const std::vector<SchemaBuffer>* buffers, const HandoverState* handover) {
    const bool is_reload = activation != Activation::Load;
    m_dynlib = std::move(mod.lib);
    m_shadow_path = std::move(mod.shadow);
    m_source_path = std::move(mod.resolved_source);
    m_active_entry_symbol = std::move(mod.entry_symbol);
    m_game_module_api = mod.module_api;
    m_game_api = mod.legacy_api;
    m_is_static = false;

    m_has_source_mtime = core::QueryLibraryMtime(m_source_path, m_source_mtime);

    auto abort_activation = [&](StrView message) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
        (void)QuiesceAndSnapshot(false);
        m_dynlib.Close();
        CleanupShadowFile();
        return false;
    };

    if (!InvokeModuleOnLoad(m_game_module_api, m_services, m_game_api, m_api, is_reload)) {
        return abort_activation("game module on_load returned false");
    }

    if (buffers != nullptr && !buffers->empty()) {
        RestoreAndMigrate(*buffers);
    }

    if (!RestoreHandoverState(m_game_module_api, m_services, is_reload, handover)) {
        return abort_activation("game module deserialize_state returned false");
    }

    m_module_active = m_game_module_api != nullptr;
    if (activation != Activation::Rollback) ++m_reload_generation;
    const Str loaded_id(ActiveGameId());
    ENGINE_LOG_CH_INFO(core::LogChannel::HotReload,
                       is_reload ? Str("reloaded game module: ") + loaded_id : Str("loaded game module: ") + loaded_id);
    m_world.EventsBus().Trigger<GameModuleLoadedEvent>(
        GameModuleLoadedEvent{loaded_id, m_reload_generation, is_reload});
    return true;
}

bool GameHost::LoadDynamic(StrView path_or_stem, cstr entry_symbol) {
    if (m_world.Dispatching()) return false;
    if (IsLoaded()) Unload();

    const Str resolved = core::ResolveModulePath(path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "game module path could not be resolved");
        return false;
    }

    ResolvedModule mod{};
    if (!OpenShadowModule(resolved, entry_symbol, m_reload_generation + 1u, mod)) {
        return false;
    }
    return ActivateLoadedModule(std::move(mod), Activation::Load, nullptr, nullptr);
}

bool GameHost::LoadStatic(contract::GameModuleEntryFn get_module_fn) {
    if (m_world.Dispatching()) return false;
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
    m_game_api = nullptr;
    m_is_static = true;
    ++m_reload_generation;

    if (m_game_module_api->on_load != nullptr && !m_game_module_api->on_load(&m_services, false)) {
        Unload();
        return false;
    }
    m_module_active = true;

    const Str loaded_id(ActiveGameId());
    m_world.EventsBus().Trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, m_reload_generation, false});
    return true;
}

bool GameHost::LoadStatic(EngineGameGetApiFn get_api_fn) {
    if (m_world.Dispatching()) return false;
    if (IsLoaded()) Unload();
    if (get_api_fn == nullptr) return false;

    const GameApi* gapi = get_api_fn();
    if (!engine_validate_legacy_game_abi(gapi)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::Engine, "static GameApi ABI validation failed");
        return false;
    }

    m_dynlib.Close();
    m_shadow_path.clear();
    m_source_path.clear();
    m_active_entry_symbol.clear();
    m_has_source_mtime = false;
    m_game_module_api = nullptr;
    m_game_api = gapi;
    m_is_static = true;
    ++m_reload_generation;

    if (m_game_api->on_load != nullptr && !m_game_api->on_load(&m_api, false)) {
        Unload();
        return false;
    }

    const Str loaded_id(ActiveGameId());
    m_world.EventsBus().Trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, m_reload_generation, false});
    return true;
}

void GameHost::Unload() {
    if (m_world.Dispatching()) return;
    if (!IsLoaded() && !m_dynlib.IsLoaded() && m_shadow_dir.empty()) return;

    (void)QuiesceAndSnapshot(false);

    m_dynlib.Close();
    CleanupShadowFile();
    if (!m_shadow_dir.empty()) {
        core::RemovePrivateTempDir(m_shadow_dir);
        m_shadow_dir.clear();
    }
    m_source_path.clear();
    m_active_entry_symbol.clear();
    m_has_source_mtime = false;
    m_is_static = false;
}

} // namespace sim
