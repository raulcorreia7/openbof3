#include <engine/core/raii/scope_exit.hpp>
#include <engine/sim/game_host.hpp>

namespace sim {

void GameHost::ClearModuleBindings() noexcept {
    m_pod_event_subs.clear();
    m_instance.reset();
    for (const StrID sys_id : m_registered_systems) {
        (void)m_runtime.Scheduler().UnregisterSystem(sys_id);
    }
    m_registered_systems.clear();
    m_extract_text_draw_count = 0u;
    m_game_module_api = nullptr;
}

bool GameHost::SuspendModule(HandoverState* handover) {
    if (!IsLoaded()) return false;
    const auto& api = *m_game_module_api;
    const bool reload = handover != nullptr;
    if (api.on_quiesce) api.on_quiesce(&m_services, reload);
    if (handover && (api.serialize_state || (api.flags & contract::kModuleFlagStateHandover))) {
        if (!SaveModuleState(handover->schema_version, handover->bytes)) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "cannot capture game state at this point");
            return false;
        }
        handover->present = true;
    }
    m_module_active = false;
    const Str unloading_id(ActiveGameId());
    m_runtime.EventsBus().Trigger<GameModuleUnloadingEvent>(
        GameModuleUnloadingEvent{unloading_id, m_reload_generation, reload});
    if (api.on_unload) api.on_unload(&m_services, reload);
    ClearModuleBindings();
    return true;
}

bool GameHost::ReloadDynamic(StrView new_path_or_stem, cstr entry_symbol) {
    return ReplaceDynamic(new_path_or_stem, entry_symbol, Activation::Reload);
}

bool GameHost::RestartDynamic() {
    return ReplaceDynamic(m_source_path, m_active_entry_symbol.c_str(), Activation::Load);
}

bool GameHost::ReplaceDynamic(StrView new_path_or_stem, cstr entry_symbol, Activation activation) {
    if (m_is_static || !IsLoaded() || m_runtime.Dispatching()) return false;

    const Str resolved = platform::os::ResolveModulePath(new_path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "reload aborted: replacement game module not found");
        return false;
    }

    // Check exports and ABI while the current instance still owns its state and services.
    ResolvedModule next_mod{};
    if (!OpenShadowModule(resolved, entry_symbol, m_reload_generation + 1u, next_mod)) return false;
    auto discard = core::raii::MakeScopeExit([&next_mod] {
        if (next_mod.shadow.empty()) return;
        next_mod.lib.Close();
        platform::os::RemoveLibraryFile(next_mod.shadow);
    });

    HandoverState handover{};
    const auto* previous_api = m_game_module_api;
    if (!SuspendModule(&handover)) return false;
    ResolvedModule previous{std::move(m_dynlib), std::move(m_shadow_path), std::move(m_source_path),
                            std::move(m_active_entry_symbol), previous_api};
    discard.Release();
    if (ActivateLoadedModule(std::move(next_mod), activation, &handover, &previous)) {
        if (!previous.shadow.empty()) platform::os::RemoveLibraryFile(previous.shadow);
        return true;
    }

    ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "restoring the previous game module");
    if (!previous.lib) {
        // Another owner pinned this image. Reacquire our handle before reusing its entry point.
        const auto& image = previous.shadow.empty() ? previous.resolved_source : previous.shadow;
        ResolvedModule pinned{};
        if (!OpenShadowLibrary(image, previous.resolved_source, previous.entry_symbol.c_str(), pinned,
                               !previous.shadow.empty()))
            return false;
        previous = std::move(pinned);
    }
    (void)ActivateLoadedModule(std::move(previous), Activation::Rollback, &handover);
    return false;
}

bool GameHost::SourceChanged() const {
    if (m_is_static || !IsLoaded() || m_source_path.empty()) return false;
    i64 current_mtime = 0;
    if (!platform::os::QueryLibraryMtime(m_source_path, current_mtime)) return false;
    return !m_has_source_mtime || current_mtime != m_source_mtime;
}

bool GameHost::PollHotReload() {
    return SourceChanged() && ReloadDynamic(m_source_path);
}

} // namespace sim
