#include <engine/sim/game_host.hpp>

#include <cstring>

namespace sim {

namespace {

template <typename HandoverT>
void CaptureModuleHandover(const contract::GameModuleContract* mod_api, const contract::HostServiceTable& services,
                           bool is_reload, HandoverT* out_handover) {
    if (!is_reload || out_handover == nullptr || mod_api == nullptr || mod_api->serialize_state == nullptr) {
        return;
    }
    auto write_cb = +[](void* ctx, u32 schema_version, const void* data, usize size) -> bool {
        auto* dst = static_cast<HandoverT*>(ctx);
        dst->schema_version = schema_version;
        dst->bytes.resize(size);
        if (size > 0 && data != nullptr) {
            std::memcpy(dst->bytes.data(), data, size);
        }
        dst->present = true;
        return true;
    };
    const contract::StateWriter writer{out_handover, write_cb};
    if (!mod_api->serialize_state(&services, &writer)) {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module serialize_state returned false");
        out_handover->present = false;
        out_handover->bytes.clear();
    }
}

} // namespace

void GameHost::QuiesceAndSnapshot(bool is_reload, HandoverState* out_handover) {
    if (!IsLoaded()) return;
    m_module_active = false;

    const Str unloading_id(ActiveGameId());
    m_runtime.EventsBus().Trigger<GameModuleUnloadingEvent>(
        GameModuleUnloadingEvent{unloading_id, m_reload_generation, is_reload});

    // 1. Notify module to quiesce async workers, audio, and transient handles before state capture or unload.
    if (m_game_module_api->on_quiesce != nullptr) {
        m_game_module_api->on_quiesce(&m_services, is_reload);
    }

    // 2. Capture versioned module state handover before on_unload when reloading.
    CaptureModuleHandover(m_game_module_api, m_services, is_reload, out_handover);

    // 3. Notify game module of unload.
    if (m_game_module_api->on_unload != nullptr) {
        m_game_module_api->on_unload(&m_services, is_reload);
    }

    // 4. Clear all flat C POD event subscriptions before dlclose so zero module code pointers remain.
    m_pod_event_subs.clear();
    // The old instance remains available through serialization and on_unload.
    // A replacement or rollback gets new storage before deserializing.
    m_instance.reset();

    // 5. Unregister all module-owned systems from PhaseScheduler.
    for (const StrID sys_id : m_registered_systems) {
        (void)m_runtime.Scheduler().UnregisterSystem(sys_id);
    }
    m_registered_systems.clear();

    m_game_module_api = nullptr;
}

bool GameHost::ReloadDynamic(StrView new_path_or_stem, cstr entry_symbol) {
    if (m_is_static || !IsLoaded() || m_runtime.Dispatching()) return false;

    const Str resolved = core::ResolveModulePath(new_path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "reload aborted: replacement game module not found");
        return false;
    }

    const Str prev_source = m_source_path;
    const Str prev_symbol = m_active_entry_symbol;
    const Str old_shadow = m_shadow_path;

    HandoverState handover{};
    QuiesceAndSnapshot(true, &handover);

    // Close old shared object and verify complete unmapping via DynLib::IsModuleMapped.
    // Keep the working shadow file until the candidate activates so a same-path overwrite can roll back.
    m_dynlib.Close();

    const Str& unmap_target = old_shadow.empty() ? prev_source : old_shadow;
    if (IsLibraryMapped(unmap_target)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "old shadow game module remained mapped after dlclose");
        return false;
    }

    ResolvedModule next_mod{};
    if (OpenShadowModule(resolved, entry_symbol, m_reload_generation + 1u, next_mod) &&
        ActivateLoadedModule(std::move(next_mod), Activation::Reload, &handover)) {
        if (!old_shadow.empty() && old_shadow != m_shadow_path) {
            core::RemoveLibraryFile(old_shadow);
        }
        return true;
    }

    // Roll back to the preserved shadow: the on-disk source may now hold the failed candidate.
    ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module reload failed; rolling back to previous module");
    const Str& rollback_path = old_shadow.empty() ? prev_source : old_shadow;
    if (!rollback_path.empty()) {
        ResolvedModule rollback_mod{};
        const cstr rollback_sym = prev_symbol.empty() ? nullptr : prev_symbol.c_str();
        if (OpenShadowLibrary(rollback_path, prev_source, rollback_sym, rollback_mod, !old_shadow.empty())) {
            (void)ActivateLoadedModule(std::move(rollback_mod), Activation::Rollback, &handover);
        }
    }
    return false;
}

bool GameHost::PollHotReload() {
    if (m_is_static || !IsLoaded() || m_source_path.empty()) return false;
    i64 current_mtime = 0;
    if (!core::QueryLibraryMtime(m_source_path, current_mtime)) return false;
    if (!m_has_source_mtime || current_mtime != m_source_mtime) {
        const Str path_copy = m_source_path;
        return ReloadDynamic(path_copy);
    }
    return false;
}

} // namespace sim
