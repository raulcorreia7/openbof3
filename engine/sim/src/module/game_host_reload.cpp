#include <engine/sim/game_host.hpp>

#include "../world/schema_copy.hpp"

#include <cstring>

namespace engine::sim {

namespace {

template <typename HandoverT>
void capture_module_handover(const GameModuleApi* mod_api, const EngineServices& services, bool is_reload,
                             HandoverT* out_handover) {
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
    const EngineStateWriter writer{out_handover, write_cb};
    if (!mod_api->serialize_state(&services, &writer)) {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module serialize_state returned false");
        out_handover->present = false;
        out_handover->bytes.clear();
    }
}

void notify_module_unload(const GameModuleApi* mod_api, const EngineServices& services, const GameApi* legacy_api,
                          const EngineApi& api, bool is_reload) {
    if (mod_api != nullptr) {
        if (mod_api->on_unload != nullptr) {
            mod_api->on_unload(&services, is_reload);
        }
    } else if (legacy_api != nullptr && legacy_api->on_unload != nullptr) {
        legacy_api->on_unload(&api, is_reload);
    }
}

template <typename BufferT, typename RegisteredCompT>
void snapshot_and_erase_components(SimWorld& world, bool is_reload,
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

            comp.snapshot_fn(&world.registry(), &sb, emit);
            out_buffers.push_back(std::move(sb));
        }

        (void)world.registry().reset(comp.storage_id);
        world.reflection().unregister_type(comp.type_id);
    }
}

} // namespace

std::vector<GameHost::SchemaBuffer> GameHost::quiesce_and_snapshot(bool is_reload, HandoverState* out_handover) {
    std::vector<SchemaBuffer> buffers;
    if (!is_loaded()) return buffers;
    module_active_ = false;

    const Str unloading_id(active_game_id());
    world_.event_bus().trigger<GameModuleUnloadingEvent>(
        GameModuleUnloadingEvent{unloading_id, reload_generation_, is_reload});

    // -1. Notify module to quiesce async workers / audio / transient handles before state capture or unload.
    if (game_module_api_ != nullptr && game_module_api_->on_quiesce != nullptr) {
        game_module_api_->on_quiesce(&services_, is_reload);
    }

    // 0. Capture versioned module state handover BEFORE on_unload when reloading a GameModuleApi module.
    capture_module_handover(game_module_api_, services_, is_reload, out_handover);

    // 1. Notify game module of unload.
    notify_module_unload(game_module_api_, services_, game_api_, api_, is_reload);

    // 2. Clear all flat C POD event subscriptions BEFORE dlclose so zero module code pointers remain.
    pod_event_subs_.clear();
    // The old instance remains available through serialization and on_unload.
    // A replacement or rollback gets new storage before deserializing.
    instance_.reset();

    // 3. Unregister all legacy game-owned systems from PhaseScheduler.
    for (const StrId sys_id : registered_systems_) {
        (void)world_.scheduler().unregister_system(sys_id);
    }
    registered_systems_.clear();

    // 4. Disconnect all legacy game-owned observers/signals.
    game_connections_.disconnect_all();

    // 5. Legacy GameApi component snapshot & storage pool erasure BEFORE dlclose.
    snapshot_and_erase_components(world_, is_reload, registered_components_, buffers);
    registered_components_.clear();

    game_module_api_ = nullptr;
    game_api_ = nullptr;
    return buffers;
}

void GameHost::restore_and_migrate(const std::vector<SchemaBuffer>& buffers) {
    for (const SchemaBuffer& sb : buffers) {
        const RegisteredComponent* target = nullptr;
        for (const RegisteredComponent& comp : registered_components_) {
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
                target->restore_fn(&world_.registry(), static_cast<u64>(entt::to_integral(sb.entities[i])), src_ptr,
                                   new_schema.size);
            }
        } else {
            const SchemaCopy transfer{old_schema, new_schema};
            std::vector<byte> migrated(new_schema.size);
            for (usize i = 0; i < entity_count; ++i) {
                std::memset(migrated.data(), 0, new_schema.size);
                const byte* src_rec = sb.raw_bytes.data() + i * old_schema.size;
                transfer.copy(src_rec, migrated.data());
                target->restore_fn(&world_.registry(), static_cast<u64>(entt::to_integral(sb.entities[i])),
                                   migrated.data(), new_schema.size);
            }
        }
    }
}

bool GameHost::reload_dynamic(StrView new_path_or_stem, cstr entry_symbol) {
    if (is_static_ || !is_loaded() || world_.dispatching()) return false;

    const Str resolved = core::resolve_module_path(new_path_or_stem);
    if (resolved.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "reload aborted: replacement game module not found");
        return false;
    }

    const Str prev_source = source_path_;
    const Str prev_symbol = active_entry_symbol_;
    const Str old_shadow = shadow_path_;

    HandoverState handover{};
    const std::vector<SchemaBuffer> buffers = quiesce_and_snapshot(true, &handover);

    // Close old shared object and verify complete unmapping via DynLib::is_module_mapped.
    // Keep the working shadow file until the candidate activates so a same-path overwrite can roll back.
    dynlib_.close();

    if (is_library_mapped(old_shadow)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "old shadow game module remained mapped after dlclose");
        return false;
    }

    ResolvedModule next_mod{};
    if (open_shadow_module(resolved, entry_symbol, reload_generation_ + 1u, next_mod) &&
        activate_loaded_module(std::move(next_mod), Activation::Reload, &buffers, &handover)) {
        if (!old_shadow.empty() && old_shadow != shadow_path_) {
            core::remove_library_file(old_shadow);
        }
        return true;
    }

    // Roll back to the preserved shadow: the on-disk source may now hold the failed candidate.
    ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module reload failed; rolling back to previous module");
    if (!old_shadow.empty()) {
        ResolvedModule rollback_mod{};
        const cstr rollback_sym = prev_symbol.empty() ? nullptr : prev_symbol.c_str();
        if (open_shadow_library(old_shadow, prev_source, rollback_sym, rollback_mod)) {
            (void)activate_loaded_module(std::move(rollback_mod), Activation::Rollback, &buffers, &handover);
        }
    }
    return false;
}

bool GameHost::poll_hot_reload() {
    if (is_static_ || !is_loaded() || source_path_.empty()) return false;
    i64 current_mtime = 0;
    if (!core::query_library_mtime(source_path_, current_mtime)) return false;
    if (!has_source_mtime_ || current_mtime != source_mtime_) {
        const Str path_copy = source_path_;
        return reload_dynamic(path_copy);
    }
    return false;
}

} // namespace engine::sim
