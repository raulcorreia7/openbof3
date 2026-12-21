#include <engine/sim/game_host.hpp>

#include <utility>

#ifndef ENGINE_GAME_PRODUCT_LEGACY_SYMBOL
  #define ENGINE_GAME_PRODUCT_LEGACY_SYMBOL ""
#endif

namespace engine::sim {

namespace {

[[nodiscard]] bool is_module_symbol(StrView sym) noexcept {
    return sym == ENGINE_GAME_MODULE_SYMBOL;
}

} // namespace

void GameHost::cleanup_shadow_file() noexcept {
    if (!shadow_path_.empty()) {
        core::remove_library_file(shadow_path_);
        shadow_path_.clear();
    }
}

bool GameHost::open_shadow_module(StrView resolved_source, cstr entry_symbol, u64 generation, ResolvedModule& out) {
    if (shadow_dir_.empty()) {
        auto dir = core::create_private_temp_dir("engine_hotreload_");
        if (!dir.has_value()) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create private shadow directory");
            return false;
        }
        shadow_dir_ = std::move(*dir);
    }

    // Each host has a private directory. A failed reload can retry the same generation.
    const Str shadow = core::copy_library_to_shadow_dir(resolved_source, shadow_dir_, generation, ++shadow_sequence_);
    if (shadow.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create shadow copy for game module");
        return false;
    }

    if (!open_shadow_library(shadow, resolved_source, entry_symbol, out)) {
        core::remove_library_file(shadow);
        return false;
    }
    return true;
}

bool GameHost::open_shadow_library(StrView shadow_path, StrView resolved_source, cstr entry_symbol,
                                   ResolvedModule& out) {
    core::DynLib lib;
    if (!lib.open(shadow_path)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to open shadow game module library");
        return false;
    }

    auto fail = [&](StrView message) {
        lib.close();
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
        return false;
    };

    const GameModuleApi* mod_api = nullptr;
    const GameApi* leg_api = nullptr;
    Str used_symbol;

    if (entry_symbol != nullptr && entry_symbol[0] != '\0') {
        void* sym = lib.symbol(entry_symbol);
        if (sym == nullptr) {
            return fail("requested game module entry symbol not found");
        }
        used_symbol = entry_symbol;
        if (is_module_symbol(entry_symbol)) {
            auto* fn = reinterpret_cast<EngineGameModuleGetApiFn>(sym);
            mod_api = fn();
            if (!engine_validate_game_module_abi(mod_api)) {
                return fail("GameModuleApi ABI validation failed");
            }
        } else {
            auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
            leg_api = fn();
            if (!engine_validate_legacy_game_abi(leg_api)) {
                return fail("GameApi ABI validation failed");
            }
        }
    } else {
        // Auto-negotiate: prefer flat C ABI GameModuleApi, fall back cleanly to legacy GameApi.
        if (void* sym = lib.symbol(ENGINE_GAME_MODULE_SYMBOL)) {
            auto* fn = reinterpret_cast<EngineGameModuleGetApiFn>(sym);
            mod_api = fn();
            if (!engine_validate_game_module_abi(mod_api)) {
                return fail("GameModuleApi ABI validation failed");
            }
            used_symbol = ENGINE_GAME_MODULE_SYMBOL;
        }

        if (mod_api == nullptr) {
            const cstr legacy_candidates[] = {ENGINE_GAME_PRODUCT_LEGACY_SYMBOL, "engine_game_get_api"};
            for (const cstr candidate : legacy_candidates) {
                if (candidate[0] == '\0') continue;
                void* sym = lib.symbol(candidate);
                if (sym == nullptr) continue;
                auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
                leg_api = fn();
                if (!engine_validate_legacy_game_abi(leg_api)) {
                    return fail("GameApi ABI validation failed");
                }
                used_symbol = candidate;
                break;
            }
        }

        if (mod_api == nullptr && leg_api == nullptr) {
            return fail("no valid game module entry point exported");
        }
    }

    out.lib = std::move(lib);
    out.shadow = Str(shadow_path);
    out.resolved_source = Str(resolved_source);
    out.entry_symbol = std::move(used_symbol);
    out.module_api = mod_api;
    out.legacy_api = leg_api;
    return true;
}

bool GameHost::activate_loaded_module(ResolvedModule&& mod, Activation activation,
                                      const std::vector<SchemaBuffer>* buffers, const HandoverState* handover) {
    const bool is_reload = activation != Activation::Load;
    dynlib_ = std::move(mod.lib);
    shadow_path_ = std::move(mod.shadow);
    source_path_ = std::move(mod.resolved_source);
    active_entry_symbol_ = std::move(mod.entry_symbol);
    game_module_api_ = mod.module_api;
    game_api_ = mod.legacy_api;
    is_static_ = false;

    has_source_mtime_ = core::query_library_mtime(source_path_, source_mtime_);

    auto abort_activation = [&](StrView message) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, message);
        (void)quiesce_and_snapshot(false);
        dynlib_.close();
        cleanup_shadow_file();
        return false;
    };

    bool load_ok = true;
    if (game_module_api_ != nullptr) {
        if (game_module_api_->on_load != nullptr) {
            load_ok = game_module_api_->on_load(&services_, is_reload);
        }
    } else if (game_api_ != nullptr && game_api_->on_load != nullptr) {
        load_ok = game_api_->on_load(&api_, is_reload);
    }

    if (!load_ok) {
        return abort_activation("game module on_load returned false");
    }

    if (buffers != nullptr && !buffers->empty()) {
        restore_and_migrate(*buffers);
    }

    if (is_reload && handover != nullptr && handover->present && game_module_api_ != nullptr &&
        game_module_api_->deserialize_state != nullptr) {
        const EngineStateView view{handover->schema_version, 0u,
                                   handover->bytes.empty() ? nullptr : handover->bytes.data(), handover->bytes.size()};
        if (!game_module_api_->deserialize_state(&services_, &view)) {
            return abort_activation("game module deserialize_state returned false");
        }
    }

    module_active_ = game_module_api_ != nullptr;
    if (activation != Activation::Rollback) ++reload_generation_;
    const Str loaded_id(active_game_id());
    ENGINE_LOG_CH_INFO(core::LogChannel::HotReload,
                       is_reload ? Str("reloaded game module: ") + loaded_id : Str("loaded game module: ") + loaded_id);
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, is_reload});
    return true;
}

bool GameHost::load_dynamic(StrView path_or_stem, cstr entry_symbol) {
    if (world_.dispatching()) return false;
    if (is_loaded()) unload();

    const Str resolved = core::resolve_module_path(path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "game module path could not be resolved");
        return false;
    }

    ResolvedModule mod{};
    if (!open_shadow_module(resolved, entry_symbol, reload_generation_ + 1u, mod)) {
        return false;
    }
    return activate_loaded_module(std::move(mod), Activation::Load, nullptr, nullptr);
}

bool GameHost::load_static(EngineGameModuleGetApiFn get_module_fn) {
    if (world_.dispatching()) return false;
    if (is_loaded()) unload();
    if (get_module_fn == nullptr) return false;

    const GameModuleApi* mod_api = get_module_fn();
    if (!engine_validate_game_module_abi(mod_api)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::Engine, "static GameModuleApi ABI validation failed");
        return false;
    }

    dynlib_.close();
    shadow_path_.clear();
    source_path_.clear();
    active_entry_symbol_.clear();
    has_source_mtime_ = false;
    game_module_api_ = mod_api;
    game_api_ = nullptr;
    is_static_ = true;
    ++reload_generation_;

    if (game_module_api_->on_load != nullptr && !game_module_api_->on_load(&services_, false)) {
        unload();
        return false;
    }
    module_active_ = true;

    const Str loaded_id(active_game_id());
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, false});
    return true;
}

bool GameHost::load_static(EngineGameGetApiFn get_api_fn) {
    if (world_.dispatching()) return false;
    if (is_loaded()) unload();
    if (get_api_fn == nullptr) return false;

    const GameApi* gapi = get_api_fn();
    if (!engine_validate_legacy_game_abi(gapi)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::Engine, "static GameApi ABI validation failed");
        return false;
    }

    dynlib_.close();
    shadow_path_.clear();
    source_path_.clear();
    active_entry_symbol_.clear();
    has_source_mtime_ = false;
    game_module_api_ = nullptr;
    game_api_ = gapi;
    is_static_ = true;
    ++reload_generation_;

    if (game_api_->on_load != nullptr && !game_api_->on_load(&api_, false)) {
        unload();
        return false;
    }

    const Str loaded_id(active_game_id());
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, false});
    return true;
}

void GameHost::unload() {
    if (world_.dispatching()) return;
    if (!is_loaded() && !dynlib_.is_loaded() && shadow_dir_.empty()) return;

    (void)quiesce_and_snapshot(false);

    dynlib_.close();
    cleanup_shadow_file();
    if (!shadow_dir_.empty()) {
        core::remove_private_temp_dir(shadow_dir_);
        shadow_dir_.clear();
    }
    source_path_.clear();
    active_entry_symbol_.clear();
    has_source_mtime_ = false;
    is_static_ = false;
}

} // namespace engine::sim
