#include <engine/sim/game_host.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <string>

namespace engine::sim {

namespace {

std::atomic<u64> g_shadow_counter{0};

[[nodiscard]] Str make_shadow_copy_in_dir(StrView original_so_path, StrView private_dir, u64 generation) {
    std::error_code ec;
    const std::filesystem::path src{Str(original_so_path)};
    if (!std::filesystem::exists(src, ec) || private_dir.empty()) {
        return {};
    }

    const u64 unique_seq = g_shadow_counter.fetch_add(1, std::memory_order_relaxed) + 1u;
    const Str stem = src.stem().string();
    const Str ext = src.extension().string();
    const Str filename = stem + "_shadow_g" + std::to_string(generation) + "_" + std::to_string(unique_seq) + ext;
    const std::filesystem::path dst = std::filesystem::path(Str(private_dir)) / filename;

    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) return {};
    return dst.string();
}

[[nodiscard]] bool is_module_symbol(StrView sym) noexcept {
    return sym == ENGINE_GAME_MODULE_SYMBOL;
}

} // namespace

void bind_meta_ctx_locator(entt::meta_ctx* ctx) noexcept {
    if (ctx != nullptr) {
        entt::locator<entt::meta_ctx>::reset(ctx, +[](entt::meta_ctx*) noexcept {});
    } else {
        entt::locator<entt::meta_ctx>::reset();
    }
}

GameHost::GameHost(SimWorld& world, core::JobSystem* jobs, core::AssetStore* assets, core::StringInterner* interner,
                   core::RngHub* rng)
    : world_(world), rng_(rng) {
    core::StringInterner* effective_interner = interner != nullptr ? interner : &core::global_interner();

    api_.abi_version = ENGINE_GAME_API_VERSION;
    api_.struct_size = static_cast<u32>(sizeof(EngineApi));
    api_.host = this;
    api_.world = &world_;
    api_.registry = &world_.registry();
    api_.meta_ctx = &world_.meta_ctx();
    api_.jobs = jobs;
    api_.assets = assets;
    api_.interner = effective_interner;
    api_.rng = rng;
    api_.alloc_fn = &core::engine_alloc;
    api_.free_fn = &core::engine_free;
    api_.register_component = &GameHost::cb_register_component;
    api_.register_system = &GameHost::cb_register_system;
    api_.track_connection = &GameHost::cb_track_connection;

    services_.abi_version = ENGINE_CONTRACT_ABI_VERSION;
    services_.struct_size = static_cast<u32>(sizeof(EngineServices));
    services_.capability_flags = ENGINE_SERVICE_CAP_LOGGING | ENGINE_SERVICE_CAP_ARENA_TLSF |
                                 ENGINE_SERVICE_CAP_POD_EVENTS | ENGINE_SERVICE_CAP_STATE_HANDOVER;
    services_.reserved = 0u;
    services_.host = this;
    services_.heap_alloc = &core::engine_alloc;
    services_.heap_free = &core::engine_free;
    services_.frame_alloc = &GameHost::cb_frame_alloc;
    services_.scene_alloc = &GameHost::cb_scene_alloc;
    services_.scene_reset = &GameHost::cb_scene_reset;
    services_.tlsf_alloc = &GameHost::cb_tlsf_alloc;
    services_.tlsf_free = &GameHost::cb_tlsf_free;
    services_.memory_telemetry = &GameHost::cb_memory_telemetry;
    services_.log_write = &GameHost::cb_log_write;
    services_.log_should_emit = &GameHost::cb_log_should_emit;
    services_.emit_event = &GameHost::cb_emit_event;
    services_.trigger_event = &GameHost::cb_trigger_event;
    services_.subscribe_event = &GameHost::cb_subscribe_event;
    services_.unsubscribe_event = &GameHost::cb_unsubscribe_event;
    services_.frame_index = &GameHost::cb_frame_index;
    services_.rng_next_u64 = &GameHost::cb_rng_next_u64;

    // Engine-internal subscription on SimWorld::event_bus() to forward POD boundary events to active module C
    // callbacks.
    world_.event_bus().connect_scoped<PodBoundaryEvent, &GameHost::on_pod_boundary_event>(host_internal_connections_,
                                                                                          *this);
}

GameHost::~GameHost() {
    unload();
    host_internal_connections_.disconnect_all();
}

StrView GameHost::active_game_id() const noexcept {
    if (game_module_api_ != nullptr && game_module_api_->game_id != nullptr) {
        return StrView{game_module_api_->game_id};
    }
    if (game_api_ != nullptr && game_api_->game_id != nullptr) {
        return StrView{game_api_->game_id};
    }
    return {};
}

bool GameHost::cb_register_component(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                     EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn) {
    if (host_ptr == nullptr || schema_ptr == nullptr || snapshot_fn == nullptr || restore_fn == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const auto& schema = *static_cast<const SchemaDesc*>(schema_ptr);
    const StrId type_id{type_id_raw};

    self.world_.reflection().register_schema(schema);

    for (RegisteredComponent& existing : self.registered_components_) {
        if (existing.type_id == type_id) {
            existing.storage_id = static_cast<entt::id_type>(storage_id_raw);
            existing.schema = schema;
            existing.snapshot_fn = snapshot_fn;
            existing.restore_fn = restore_fn;
            return true;
        }
    }

    self.registered_components_.push_back(RegisteredComponent{
        type_id,
        static_cast<entt::id_type>(storage_id_raw),
        schema,
        snapshot_fn,
        restore_fn,
    });
    return true;
}

bool GameHost::cb_register_system(void* host_ptr, u8 phase_raw, u64 system_id_raw, EngineGameSystemFn fn,
                                  void* user_data, i32 priority) {
    if (host_ptr == nullptr || fn == nullptr || phase_raw >= static_cast<u8>(SimPhase::Count)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrId sys_id{system_id_raw};
    const auto phase = static_cast<SimPhase>(phase_raw);

    self.world_.scheduler().register_system(
        phase, sys_id, [fn, user_data](entt::registry& reg, f64 dt) { fn(&reg, dt, user_data); }, priority);

    self.registered_systems_.push_back(sys_id);
    return true;
}

void GameHost::cb_track_connection(void* host_ptr, void* scoped_conn_ptr) {
    if (host_ptr == nullptr || scoped_conn_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    auto& conn = *static_cast<entt::scoped_connection*>(scoped_conn_ptr);
    self.game_connections_.add(std::move(conn));
}

void* GameHost::cb_frame_alloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.world_.memory().frame_alloc(size, align);
}

void* GameHost::cb_scene_alloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.world_.memory().scene_alloc(size, align);
}

void GameHost::cb_scene_reset(void* host_ptr, cstr scene_name, bool decommit_excess) {
    if (host_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.world_.reset_scene(scene_name != nullptr ? StrView{scene_name} : StrView{}, decommit_excess);
}

void* GameHost::cb_tlsf_alloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.world_.memory().tlsf_alloc(size, align);
}

void GameHost::cb_tlsf_free(void* host_ptr, void* ptr) {
    if (host_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.world_.memory().tlsf_free(ptr);
}

bool GameHost::cb_memory_telemetry(void* host_ptr, EngineMemoryTelemetry* out_telemetry) {
    if (host_ptr == nullptr || out_telemetry == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const core::MemoryTelemetry t = self.world_.memory().telemetry();
    out_telemetry->frame_index = t.frame_index;
    out_telemetry->frame_used = t.frame_used;
    out_telemetry->frame_committed = t.frame_committed;
    out_telemetry->frame_high_water = t.frame_high_water;
    out_telemetry->previous_frame_used = t.previous_frame_used;
    out_telemetry->scene_generation = t.scene_generation;
    out_telemetry->scene_used = t.scene_used;
    out_telemetry->scene_committed = t.scene_committed;
    out_telemetry->scene_high_water = t.scene_high_water;
    out_telemetry->tlsf_used = t.tlsf_used;
    out_telemetry->tlsf_capacity = t.tlsf_capacity;
    out_telemetry->tlsf_live_blocks = t.tlsf_live_blocks;
    return true;
}

void GameHost::cb_log_write(u8 channel, u8 level, cstr file, u32 line, cstr message) {
    if (message == nullptr) return;
    const auto ch = channel < static_cast<u8>(core::LogChannel::Count) ? static_cast<core::LogChannel>(channel)
                                                                       : core::LogChannel::Game;
    const auto lvl =
        level <= static_cast<u8>(core::LogLevel::Off) ? static_cast<core::LogLevel>(level) : core::LogLevel::Info;
    core::log_emit(ch, lvl, StrView{message}, file, line);
}

bool GameHost::cb_log_should_emit(u8 channel, u8 level) {
    const auto ch = channel < static_cast<u8>(core::LogChannel::Count) ? static_cast<core::LogChannel>(channel)
                                                                       : core::LogChannel::Game;
    const auto lvl =
        level <= static_cast<u8>(core::LogLevel::Off) ? static_cast<core::LogLevel>(level) : core::LogLevel::Info;
    return core::should_log(ch, lvl);
}

bool GameHost::cb_emit_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    PodBoundaryEvent ev{};
    ev.type_id = event_type_id;
    if (payload_size > 0) {
        ev.payload.resize(payload_size);
        std::memcpy(ev.payload.data(), payload, payload_size);
    }
    self.world_.event_bus().emit<PodBoundaryEvent>(std::move(ev));
    return true;
}

bool GameHost::cb_trigger_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    PodBoundaryEvent ev{};
    ev.type_id = event_type_id;
    if (payload_size > 0) {
        ev.payload.resize(payload_size);
        std::memcpy(ev.payload.data(), payload, payload_size);
    }
    self.world_.event_bus().trigger<PodBoundaryEvent>(ev);
    return true;
}

EngineEventSubHandle GameHost::cb_subscribe_event(void* host_ptr, u64 event_type_id, EnginePodEventFn fn,
                                                  void* user_data) {
    if (host_ptr == nullptr || fn == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const EngineEventSubHandle handle = self.next_pod_sub_handle_++;
    self.pod_event_subs_.push_back(PodEventSub{handle, event_type_id, fn, user_data});
    return handle;
}

void GameHost::cb_unsubscribe_event(void* host_ptr, EngineEventSubHandle handle) {
    if (host_ptr == nullptr || handle == 0u) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    std::erase_if(self.pod_event_subs_, [handle](const PodEventSub& s) { return s.handle == handle; });
}

u64 GameHost::cb_frame_index(void* host_ptr) {
    if (host_ptr == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.world_.memory().frame_arena().frame_index();
}

u64 GameHost::cb_rng_next_u64(void* host_ptr, u64 stream_id) {
    if (host_ptr == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    if (self.rng_ == nullptr) return 0u;
    const StrId id = stream_id != 0u ? StrId{stream_id} : core::RngHub::kStreamBattle;
    return self.rng_->stream(id).next_u64();
}

void GameHost::on_pod_boundary_event(const PodBoundaryEvent& ev) {
    // Snapshot count so re-entrant subscribe/unsubscribe during dispatch stays safe.
    const std::vector<PodEventSub> snapshot = pod_event_subs_;
    const void* data = ev.payload.empty() ? nullptr : ev.payload.data();
    const usize size = ev.payload.size();
    for (const PodEventSub& sub : snapshot) {
        if (sub.type_id == ev.type_id && sub.fn != nullptr) {
            sub.fn(ev.type_id, data, size, sub.user_data);
        }
    }
}

bool GameHost::is_library_mapped(StrView path_substring) noexcept {
    return core::DynLib::is_module_mapped(path_substring);
}

void GameHost::cleanup_shadow_file() noexcept {
    if (!shadow_path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(shadow_path_, ec);
        shadow_path_.clear();
    }
}

std::vector<GameHost::SchemaBuffer> GameHost::quiesce_and_snapshot(bool is_reload, HandoverState* out_handover) {
    std::vector<SchemaBuffer> buffers;
    if (!is_loaded()) return buffers;

    const Str unloading_id(active_game_id());
    world_.event_bus().trigger<GameModuleUnloadingEvent>(
        GameModuleUnloadingEvent{unloading_id, reload_generation_, is_reload});

    // -1. Notify module to quiesce async workers / audio / transient handles before state capture or unload.
    if (game_module_api_ != nullptr && game_module_api_->on_quiesce != nullptr) {
        game_module_api_->on_quiesce(&services_, is_reload);
    }

    // 0. Capture versioned module state handover BEFORE on_unload when reloading a GameModuleApi module.
    if (is_reload && out_handover != nullptr && game_module_api_ != nullptr &&
        game_module_api_->serialize_state != nullptr) {
        auto write_cb = +[](void* ctx, u32 schema_version, const void* data, usize size) -> bool {
            auto* dst = static_cast<HandoverState*>(ctx);
            dst->schema_version = schema_version;
            dst->bytes.resize(size);
            if (size > 0 && data != nullptr) {
                std::memcpy(dst->bytes.data(), data, size);
            }
            dst->present = true;
            return true;
        };
        const EngineStateWriter writer{out_handover, write_cb};
        if (!game_module_api_->serialize_state(&services_, &writer)) {
            ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module serialize_state returned false");
            out_handover->present = false;
            out_handover->bytes.clear();
        }
    }

    // 1. Notify game module of unload.
    if (game_module_api_ != nullptr) {
        if (game_module_api_->on_unload != nullptr) {
            game_module_api_->on_unload(&services_, is_reload);
        }
    } else if (game_api_ != nullptr && game_api_->on_unload != nullptr) {
        game_api_->on_unload(&api_, is_reload);
    }

    // 2. Clear all flat C POD event subscriptions BEFORE dlclose so zero module code pointers remain.
    pod_event_subs_.clear();

    // 3. Unregister all legacy game-owned systems from PhaseScheduler.
    for (const StrId sys_id : registered_systems_) {
        (void)world_.scheduler().unregister_system(sys_id);
    }
    registered_systems_.clear();

    // 4. Disconnect all legacy game-owned observers/signals.
    game_connections_.disconnect_all();

    // 5. Legacy GameApi component snapshot & storage pool erasure BEFORE dlclose.
    buffers.reserve(registered_components_.size());
    for (const RegisteredComponent& comp : registered_components_) {
        if (is_reload && comp.snapshot_fn != nullptr) {
            SchemaBuffer sb{};
            sb.type_id = comp.type_id;
            sb.old_schema = comp.schema;

            auto emit = +[](void* ctx, u64 entity_bits, const void* data, usize size) {
                auto* out = static_cast<SchemaBuffer*>(ctx);
                out->entities.push_back(static_cast<entt::entity>(entity_bits));
                const usize old_size = out->raw_bytes.size();
                out->raw_bytes.resize(old_size + size);
                if (size > 0 && data != nullptr) {
                    std::memcpy(out->raw_bytes.data() + old_size, data, size);
                }
            };

            comp.snapshot_fn(&world_.registry(), &sb, emit);
            buffers.push_back(std::move(sb));
        }

        (void)world_.registry().reset(comp.storage_id);
        world_.reflection().unregister_type(comp.type_id);
    }
    registered_components_.clear();

    bind_meta_ctx_locator(nullptr);
    game_module_api_ = nullptr;
    game_api_ = nullptr;
    return buffers;
}

bool GameHost::restore_and_migrate(const std::vector<SchemaBuffer>& buffers) {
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
            struct CopySpan {
                usize old_off;
                usize new_off;
                usize len;
            };
            std::vector<CopySpan> copies;
            for (const FieldDesc& nf : new_schema.fields) {
                for (const FieldDesc& of : old_schema.fields) {
                    if (of.name == nf.name && of.kind == nf.kind && of.size == nf.size &&
                        of.offset + of.size <= old_schema.size && nf.offset + nf.size <= new_schema.size) {
                        copies.push_back(CopySpan{of.offset, nf.offset, nf.size});
                        break;
                    }
                }
            }

            std::vector<byte> migrated(new_schema.size);
            for (usize i = 0; i < entity_count; ++i) {
                std::memset(migrated.data(), 0, new_schema.size);
                const byte* src_rec = sb.raw_bytes.data() + i * old_schema.size;
                for (const CopySpan& cp : copies) {
                    std::memcpy(migrated.data() + cp.new_off, src_rec + cp.old_off, cp.len);
                }
                target->restore_fn(&world_.registry(), static_cast<u64>(entt::to_integral(sb.entities[i])),
                                   migrated.data(), new_schema.size);
            }
        }
    }
    return true;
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

    const Str shadow = make_shadow_copy_in_dir(resolved_source, shadow_dir_, generation);
    if (shadow.empty()) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to create shadow copy for game module");
        return false;
    }

    core::DynLib lib;
    if (!lib.open(shadow)) {
        std::error_code ec;
        std::filesystem::remove(shadow, ec);
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "failed to open shadow game module library");
        return false;
    }

    const GameModuleApi* mod_api = nullptr;
    const GameApi* leg_api = nullptr;
    Str used_symbol;

    if (entry_symbol != nullptr && entry_symbol[0] != '\0') {
        void* sym = lib.symbol(entry_symbol);
        if (sym == nullptr) {
            lib.close();
            std::error_code ec;
            std::filesystem::remove(shadow, ec);
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "requested game module entry symbol not found");
            return false;
        }
        used_symbol = entry_symbol;
        if (is_module_symbol(entry_symbol)) {
            auto* fn = reinterpret_cast<EngineGameModuleGetApiFn>(sym);
            mod_api = fn();
            if (!engine_validate_game_module_abi(mod_api)) {
                lib.close();
                std::error_code ec;
                std::filesystem::remove(shadow, ec);
                ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "GameModuleApi ABI validation failed");
                return false;
            }
        } else {
            auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
            leg_api = fn();
            if (!engine_validate_legacy_game_abi(leg_api)) {
                lib.close();
                std::error_code ec;
                std::filesystem::remove(shadow, ec);
                ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "GameApi ABI validation failed");
                return false;
            }
        }
    } else {
        // Auto-negotiate: prefer flat C ABI GameModuleApi, fall back cleanly to legacy GameApi.
        if (void* sym = lib.symbol(ENGINE_GAME_MODULE_SYMBOL)) {
            auto* fn = reinterpret_cast<EngineGameModuleGetApiFn>(sym);
            mod_api = fn();
            if (!engine_validate_game_module_abi(mod_api)) {
                lib.close();
                std::error_code ec;
                std::filesystem::remove(shadow, ec);
                ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "GameModuleApi ABI validation failed");
                return false;
            }
            used_symbol = ENGINE_GAME_MODULE_SYMBOL;
        }

        if (mod_api == nullptr) {
            if (void* sym = lib.symbol("engine_game_get_api")) {
                auto* fn = reinterpret_cast<EngineGameGetApiFn>(sym);
                leg_api = fn();
                if (!engine_validate_legacy_game_abi(leg_api)) {
                    lib.close();
                    std::error_code ec;
                    std::filesystem::remove(shadow, ec);
                    ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "GameApi ABI validation failed");
                    return false;
                }
                used_symbol = "engine_game_get_api";
            }
        }

        if (mod_api == nullptr && leg_api == nullptr) {
            lib.close();
            std::error_code ec;
            std::filesystem::remove(shadow, ec);
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "no valid game module entry point exported");
            return false;
        }
    }

    out.lib = std::move(lib);
    out.shadow = shadow;
    out.resolved_source = Str(resolved_source);
    out.entry_symbol = std::move(used_symbol);
    out.module_api = mod_api;
    out.legacy_api = leg_api;
    return true;
}

bool GameHost::activate_loaded_module(ResolvedModule&& mod, bool is_reload, const std::vector<SchemaBuffer>* buffers,
                                      const HandoverState* handover) {
    dynlib_ = std::move(mod.lib);
    shadow_path_ = std::move(mod.shadow);
    source_path_ = std::move(mod.resolved_source);
    active_entry_symbol_ = std::move(mod.entry_symbol);
    game_module_api_ = mod.module_api;
    game_api_ = mod.legacy_api;
    is_static_ = false;

    std::error_code ec;
    source_mtime_ = std::filesystem::last_write_time(source_path_, ec);
    has_source_mtime_ = !ec;

    if (game_api_ != nullptr) {
        bind_meta_ctx_locator(&world_.meta_ctx());
    }

    bool load_ok = true;
    if (game_module_api_ != nullptr) {
        if (game_module_api_->on_load != nullptr) {
            load_ok = game_module_api_->on_load(&services_, is_reload);
        }
    } else if (game_api_ != nullptr && game_api_->on_load != nullptr) {
        load_ok = game_api_->on_load(&api_, is_reload);
    }

    if (!load_ok) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "game module on_load returned false");
        (void)quiesce_and_snapshot(false);
        dynlib_.close();
        cleanup_shadow_file();
        return false;
    }

    if (buffers != nullptr && !buffers->empty()) {
        if (!restore_and_migrate(*buffers)) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "component schema migration failed");
            (void)quiesce_and_snapshot(false);
            dynlib_.close();
            cleanup_shadow_file();
            return false;
        }
    }

    if (is_reload && handover != nullptr && handover->present && game_module_api_ != nullptr &&
        game_module_api_->deserialize_state != nullptr) {
        const EngineStateView view{handover->schema_version, 0u,
                                   handover->bytes.empty() ? nullptr : handover->bytes.data(), handover->bytes.size()};
        if (!game_module_api_->deserialize_state(&services_, &view)) {
            ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "game module deserialize_state returned false");
            (void)quiesce_and_snapshot(false);
            dynlib_.close();
            cleanup_shadow_file();
            return false;
        }
    }

    ++reload_generation_;
    const Str loaded_id(active_game_id());
    ENGINE_LOG_CH_INFO(core::LogChannel::HotReload,
                       is_reload ? Str("reloaded game module: ") + loaded_id : Str("loaded game module: ") + loaded_id);
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, is_reload});
    return true;
}

bool GameHost::load_dynamic(StrView path_or_stem, cstr entry_symbol) {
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
    return activate_loaded_module(std::move(mod), false, nullptr, nullptr);
}

bool GameHost::reload_dynamic(StrView new_path_or_stem, cstr entry_symbol) {
    if (is_static_ || !is_loaded()) return false;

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
    dynlib_.close();
    cleanup_shadow_file();

    if (is_library_mapped(old_shadow)) {
        ENGINE_LOG_CH_ERROR(core::LogChannel::HotReload, "old shadow game module remained mapped after dlclose");
        return false;
    }

    ResolvedModule next_mod{};
    if (open_shadow_module(resolved, entry_symbol, reload_generation_ + 1u, next_mod) &&
        activate_loaded_module(std::move(next_mod), true, &buffers, &handover)) {
        return true;
    }

    // Rollback cleanly to the previously working module and restore versioned state handover.
    const u64 pre_rollback_gen = reload_generation_;
    ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "game module reload failed; rolling back to previous module");
    if (!prev_source.empty()) {
        ResolvedModule rollback_mod{};
        const cstr rollback_sym = prev_symbol.empty() ? nullptr : prev_symbol.c_str();
        if (open_shadow_module(prev_source, rollback_sym, reload_generation_ + 1u, rollback_mod)) {
            if (activate_loaded_module(std::move(rollback_mod), true, &buffers, &handover)) {
                reload_generation_ = pre_rollback_gen;
            }
        }
    }
    return false;
}

bool GameHost::poll_hot_reload() {
    if (is_static_ || !is_loaded() || source_path_.empty()) return false;
    std::error_code ec;
    const auto current_mtime = std::filesystem::last_write_time(source_path_, ec);
    if (ec) return false;
    if (!has_source_mtime_ || current_mtime != source_mtime_) {
        const Str path_copy = source_path_;
        return reload_dynamic(path_copy);
    }
    return false;
}

bool GameHost::load_static(EngineGameModuleGetApiFn get_module_fn) {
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

    const Str loaded_id(active_game_id());
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, false});
    return true;
}

bool GameHost::load_static(EngineGameGetApiFn get_api_fn) {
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

    bind_meta_ctx_locator(&world_.meta_ctx());
    if (game_api_->on_load != nullptr && !game_api_->on_load(&api_, false)) {
        unload();
        return false;
    }

    const Str loaded_id(active_game_id());
    world_.event_bus().trigger<GameModuleLoadedEvent>(GameModuleLoadedEvent{loaded_id, reload_generation_, false});
    return true;
}

void GameHost::unload() {
    if (!is_loaded() && !dynlib_.is_loaded() && shadow_dir_.empty()) return;

    (void)quiesce_and_snapshot(false);

    dynlib_.close();
    cleanup_shadow_file();
    if (!shadow_dir_.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(shadow_dir_, ec);
        shadow_dir_.clear();
    }
    source_path_.clear();
    active_entry_symbol_.clear();
    has_source_mtime_ = false;
    is_static_ = false;
}

void GameHost::tick(f64 dt) {
    world_.tick(dt);
    if (game_module_api_ != nullptr) {
        if (game_module_api_->on_tick != nullptr) {
            game_module_api_->on_tick(&services_, dt);
        }
    } else if (game_api_ != nullptr && game_api_->on_tick != nullptr) {
        game_api_->on_tick(&api_, dt);
    }
}

void GameHost::render_extract(f64 alpha) {
    const f64 clamped = std::clamp(alpha, 0.0, 1.0);
    if (game_module_api_ != nullptr && game_module_api_->on_render_extract != nullptr) {
        game_module_api_->on_render_extract(&services_, clamped);
    } else if (game_api_ != nullptr) {
        world_.event_bus().trigger<RenderExtractEvent>(RenderExtractEvent{clamped});
    }
}

} // namespace engine::sim
