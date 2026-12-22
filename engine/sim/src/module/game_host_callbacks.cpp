#include <engine/sim/game_host.hpp>

#include <cstring>

namespace engine::sim {

namespace {

[[nodiscard]] core::LogChannel clamp_log_channel(u8 channel) noexcept {
    return channel < static_cast<u8>(core::LogChannel::Count) ? static_cast<core::LogChannel>(channel)
                                                              : core::LogChannel::Game;
}

[[nodiscard]] core::LogLevel clamp_log_level(u8 level) noexcept {
    return level <= static_cast<u8>(core::LogLevel::Off) ? static_cast<core::LogLevel>(level) : core::LogLevel::Info;
}

[[nodiscard]] PodBoundaryEvent make_pod_boundary_event(u64 event_type_id, const void* payload, usize payload_size) {
    PodBoundaryEvent ev{};
    ev.type_id = event_type_id;
    if (payload_size > 0) {
        ev.payload.resize(payload_size);
        std::memcpy(ev.payload.data(), payload, payload_size);
    }
    return ev;
}

} // namespace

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

    const bool registered = self.world_.scheduler().try_register_system(
        phase, sys_id, [fn, user_data](entt::registry& reg, f64 dt) { fn(&reg, dt, user_data); }, priority);
    if (!registered) return false;

    self.registered_systems_.push_back(sys_id);
    return true;
}

bool GameHost::cb_register_module_system(void* host_ptr, u8 phase_raw, cstr system_id, EngineSimSystemFn fn,
                                         void* user_data, i32 priority) {
    if (host_ptr == nullptr || system_id == nullptr || system_id[0] == '\0' || fn == nullptr ||
        phase_raw >= static_cast<u8>(SimPhase::Count)) {
        return false;
    }
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrId sys_id{StrView{system_id}};
    const auto phase = static_cast<SimPhase>(phase_raw);

    const bool registered = self.world_.scheduler().try_register_system(
        phase, sys_id, [fn, user_data](entt::registry&, f64 dt) { fn(dt, user_data); }, priority);
    if (!registered) return false;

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
    core::log_emit(clamp_log_channel(channel), clamp_log_level(level), StrView{message}, file, line);
}

bool GameHost::cb_log_should_emit(u8 channel, u8 level) {
    return core::should_log(clamp_log_channel(channel), clamp_log_level(level));
}

bool GameHost::cb_emit_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.world_.event_bus().emit<PodBoundaryEvent>(make_pod_boundary_event(event_type_id, payload, payload_size));
    return true;
}

bool GameHost::cb_trigger_event(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const PodBoundaryEvent ev = make_pod_boundary_event(event_type_id, payload, payload_size);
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

} // namespace engine::sim
