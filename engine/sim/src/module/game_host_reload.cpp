#include <engine/sim/game_host.hpp>

#include "../world/schema_copy.hpp"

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

void NotifyModuleUnload(const contract::GameModuleContract* mod_api, const contract::HostServiceTable& services,
                        const GameApi* legacy_api, const EngineApi& api, bool is_reload) {
    if (mod_api != nullptr) {
        if (mod_api->on_unload != nullptr) {
            mod_api->on_unload(&services, is_reload);
        }
    } else if (legacy_api != nullptr && legacy_api->on_unload != nullptr) {
        legacy_api->on_unload(&api, is_reload);
    }
}

template <typename BufferT, typename RegisteredCompT>
void SnapshotAndEraseComponents(SimWorld& world, bool is_reload,
                                const std::vector<RegisteredCompT>& registered_components,
                                std::vector<BufferT>& out_buffers) {
    out_buffers.reserve(registered_components.size());
    for (const RegisteredCompT& comp : registered_components) {
        if (is_reload && comp.snapshot_fn != nullptr) {
            BufferT sb{};
            sb.type_id = comp.type_id;
            sb.old_schema = comp.schema;

            auto emit = +[](void* ctx, u64 entity_bits, const void* data, usize size) {
                auto* out = static_cast<BufferT*>(ctx);
                out->entities.push_back(static_cast<entt::entity>(entity_bits));
                const usize old_size = out->raw_bytes.size();
                out->raw_bytes.resize(old_size + size);
                if (size > 0 && data != nullptr) {
                    std::memcpy(out->raw_bytes.data() + old_size, data, size);
                }
            };

            comp.snapshot_fn(&world.Registry(), &sb, emit);
            out_buffers.push_back(std::move(sb));
        }

        (void)world.Registry().reset(comp.storage_id);
        world.Reflection().UnregisterType(comp.type_id);
    }
}

} // namespace

std::vector<GameHost::SchemaBuffer> GameHost::QuiesceAndSnapshot(bool is_reload, HandoverState* out_handover) {
    std::vector<SchemaBuffer> buffers;
    if (!IsLoaded()) return buffers;
    m_module_active = false;

    const Str unloading_id(ActiveGameId());
    m_world.EventsBus().Trigger<GameModuleUnloadingEvent>(
        GameModuleUnloadingEvent{unloading_id, m_reload_generation, is_reload});

    // -1. Notify module to quiesce async workers / audio / transient handles before state capture or unload.
    if (m_game_module_api != nullptr && m_game_module_api->on_quiesce != nullptr) {
        m_game_module_api->on_quiesce(&m_services, is_reload);
    }

    // 0. Capture versioned module state handover BEFORE on_unload when reloading a GameModuleApi module.
    CaptureModuleHandover(m_game_module_api, m_services, is_reload, out_handover);

    // 1. Notify game module of unload.
    NotifyModuleUnload(m_game_module_api, m_services, m_game_api, m_api, is_reload);

    // 2. Clear all flat C POD event subscriptions BEFORE dlclose so zero module code pointers remain.
    m_pod_event_subs.clear();
    // The old instance remains available through serialization and on_unload.
    // A replacement or rollback gets new storage before deserializing.
    m_instance.reset();

    // 3. Unregister all legacy game-owned systems from PhaseScheduler.
    for (const StrID sys_id : m_registered_systems) {
        (void)m_world.Scheduler().UnregisterSystem(sys_id);
    }
    m_registered_systems.clear();

    // 4. Disconnect all legacy game-owned observers/signals.
    m_game_connections.DisconnectAll();

    // 5. Legacy GameApi component snapshot & storage pool erasure BEFORE dlclose.
    SnapshotAndEraseComponents(m_world, is_reload, m_registered_components, buffers);
    m_registered_components.clear();

    m_game_module_api = nullptr;
    m_game_api = nullptr;
    return buffers;
}

void GameHost::RestoreAndMigrate(const std::vector<SchemaBuffer>& buffers) {
    for (const SchemaBuffer& sb : buffers) {
        const RegisteredComponent* target = nullptr;
        for (const RegisteredComponent& comp : m_registered_components) {
            if (comp.type_id == sb.type_id) {
                target = &comp;
                break;
            }
        }
        if (target == nullptr || target->restore_fn == nullptr) {
            continue;
        }

        const usize entity_count = sb.entities.size();
        if (entity_count == 0) continue;

        const SchemaDesc& old_schema = sb.old_schema;
        const SchemaDesc& new_schema = target->schema;

        if (old_schema.layout_hash == new_schema.layout_hash && old_schema.size == new_schema.size) {
            for (usize i = 0; i < entity_count; ++i) {
                const byte* src_ptr = sb.raw_bytes.data() + i * old_schema.size;
                target->restore_fn(&m_world.Registry(), static_cast<u64>(entt::to_integral(sb.entities[i])), src_ptr,
                                   new_schema.size);
            }
        } else {
            const SchemaCopy transfer{old_schema, new_schema};
            std::vector<byte> migrated(new_schema.size);
            for (usize i = 0; i < entity_count; ++i) {
                std::memset(migrated.data(), 0, new_schema.size);
                const byte* src_rec = sb.raw_bytes.data() + i * old_schema.size;
                transfer.Copy(src_rec, migrated.data());
                target->restore_fn(&m_world.Registry(), static_cast<u64>(entt::to_integral(sb.entities[i])),
                                   migrated.data(), new_schema.size);
            }
        }
    }
}

bool GameHost::ReloadDynamic(StrView new_path_or_stem, cstr entry_symbol) {
    if (m_is_static || !IsLoaded() || m_world.Dispatching()) return false;

    const Str resolved = core::ResolveModulePath(new_path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "reload aborted: replacement game module not found");
        return false;
    }

    const Str prev_source = m_source_path;
    const Str prev_symbol = m_active_entry_symbol;
    const Str old_shadow = m_shadow_path;

    HandoverState handover{};
    const std::vector<SchemaBuffer> buffers = QuiesceAndSnapshot(true, &handover);

    // Close old shared object and verify complete unmapping via DynLib::is_module_mapped.
    // Keep the working shadow file until the candidate activates so a same-path overwrite can roll back.
    m_dynlib.Close();

    if (IsLibraryMapped(old_shadow)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "old shadow game module remained mapped after dlclose");
        return false;
    }

    ResolvedModule next_mod{};
    if (OpenShadowModule(resolved, entry_symbol, m_reload_generation + 1u, next_mod) &&
        ActivateLoadedModule(std::move(next_mod), Activation::Reload, &buffers, &handover)) {
        if (!old_shadow.empty() && old_shadow != m_shadow_path) {
            core::RemoveLibraryFile(old_shadow);
        }
        return true;
    }

    // Roll back to the preserved shadow: the on-disk source may now hold the failed candidate.
    ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module reload failed; rolling back to previous module");
    if (!old_shadow.empty()) {
        ResolvedModule rollback_mod{};
        const cstr rollback_sym = prev_symbol.empty() ? nullptr : prev_symbol.c_str();
        if (OpenShadowLibrary(old_shadow, prev_source, rollback_sym, rollback_mod)) {
            (void)ActivateLoadedModule(std::move(rollback_mod), Activation::Rollback, &buffers, &handover);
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
