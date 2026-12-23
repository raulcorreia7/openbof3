#include <engine/sim/game_host.hpp>

#include <cstring>

namespace sim {

namespace {

[[nodiscard]] core::LogChannel ClampLogChannel(u8 channel) noexcept {
    return channel < static_cast<u8>(core::LogChannel::Count) ? static_cast<core::LogChannel>(channel)
                                                              : core::LogChannel::Game;
}

[[nodiscard]] core::LogLevel ClampLogLevel(u8 level) noexcept {
    return level <= static_cast<u8>(core::LogLevel::Off) ? static_cast<core::LogLevel>(level) : core::LogLevel::Info;
}

[[nodiscard]] PodBoundaryEvent MakePodBoundaryEvent(u64 event_type_id, const void* payload, usize payload_size) {
    PodBoundaryEvent ev{};
    ev.type_id = event_type_id;
    if (payload_size > 0) {
        ev.payload.resize(payload_size);
        std::memcpy(ev.payload.data(), payload, payload_size);
    }
    return ev;
}

} // namespace

bool GameHost::CbRegisterComponent(void* host_ptr, u64 type_id_raw, u64 storage_id_raw, const void* schema_ptr,
                                   EngineGameSnapshotFn snapshot_fn, EngineGameRestoreFn restore_fn) {
    if (host_ptr == nullptr || schema_ptr == nullptr || snapshot_fn == nullptr || restore_fn == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const auto& schema = *static_cast<const SchemaDesc*>(schema_ptr);
    const StrID type_id{type_id_raw};

    self.m_world.Reflection().RegisterSchema(schema);

    for (RegisteredComponent& existing : self.m_registered_components) {
        if (existing.type_id == type_id) {
            existing.storage_id = static_cast<entt::id_type>(storage_id_raw);
            existing.schema = schema;
            existing.snapshot_fn = snapshot_fn;
            existing.restore_fn = restore_fn;
            return true;
        }
    }

    self.m_registered_components.push_back(RegisteredComponent{
        type_id,
        static_cast<entt::id_type>(storage_id_raw),
        schema,
        snapshot_fn,
        restore_fn,
    });
    return true;
}

bool GameHost::CbRegisterSystem(void* host_ptr, u8 phase_raw, u64 system_id_raw, EngineGameSystemFn fn, void* user_data,
                                i32 priority) {
    if (host_ptr == nullptr || fn == nullptr || phase_raw >= static_cast<u8>(SimPhase::Count)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrID sys_id{system_id_raw};
    const auto phase = static_cast<SimPhase>(phase_raw);

    const bool registered = self.m_world.Scheduler().TryRegisterSystem(
        phase, sys_id, [fn, user_data](entt::registry& reg, f64 dt) { fn(&reg, dt, user_data); }, priority);
    if (!registered) return false;

    self.m_registered_systems.push_back(sys_id);
    return true;
}

bool GameHost::CbRegisterModuleSystem(void* host_ptr, u8 phase_raw, cstr system_id, contract::SimSystemFn fn,
                                      void* user_data, i32 priority) {
    if (host_ptr == nullptr || system_id == nullptr || system_id[0] == '\0' || fn == nullptr ||
        phase_raw >= static_cast<u8>(SimPhase::Count)) {
        return false;
    }
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrID sys_id{StrView{system_id}};
    const auto phase = static_cast<SimPhase>(phase_raw);

    const bool registered = self.m_world.Scheduler().TryRegisterSystem(
        phase, sys_id, [fn, user_data](entt::registry&, f64 dt) { fn(dt, user_data); }, priority);
    if (!registered) return false;

    self.m_registered_systems.push_back(sys_id);
    return true;
}

void GameHost::CbTrackConnection(void* host_ptr, void* scoped_conn_ptr) {
    if (host_ptr == nullptr || scoped_conn_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    auto& conn = *static_cast<entt::scoped_connection*>(scoped_conn_ptr);
    self.m_game_connections.Add(std::move(conn));
}

void* GameHost::CbFrameAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_world.Memory().FrameAlloc(size, align);
}

void* GameHost::CbSceneAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_world.Memory().SceneAlloc(size, align);
}

void GameHost::CbSceneReset(void* host_ptr, cstr scene_name, bool decommit_excess) {
    if (host_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.m_world.ResetScene(scene_name != nullptr ? StrView{scene_name} : StrView{}, decommit_excess);
}

void* GameHost::CbTlsfAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_world.Memory().TlsfAlloc(size, align);
}

void GameHost::CbTlsfFree(void* host_ptr, void* ptr) {
    if (host_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.m_world.Memory().TlsfFree(ptr);
}

bool GameHost::CbMemoryTelemetry(void* host_ptr, contract::MemoryStats* out_telemetry) {
    if (host_ptr == nullptr || out_telemetry == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const core::MemoryTelemetry t = self.m_world.Memory().Telemetry();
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

void GameHost::CbLogWrite(u8 channel, u8 level, cstr file, u32 line, cstr message) {
    if (message == nullptr) return;
    core::LogEmit(ClampLogChannel(channel), ClampLogLevel(level), StrView{message}, file, line);
}

bool GameHost::CbLogShouldEmit(u8 channel, u8 level) {
    return core::ShouldLog(ClampLogChannel(channel), ClampLogLevel(level));
}

bool GameHost::CbEmitEvent(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.m_world.EventsBus().Emit<PodBoundaryEvent>(MakePodBoundaryEvent(event_type_id, payload, payload_size));
    return true;
}

bool GameHost::CbTriggerEvent(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const PodBoundaryEvent ev = MakePodBoundaryEvent(event_type_id, payload, payload_size);
    self.m_world.EventsBus().Trigger<PodBoundaryEvent>(ev);
    return true;
}

contract::EventSubscription GameHost::CbSubscribeEvent(void* host_ptr, u64 event_type_id, contract::PodEventFn fn,
                                                       void* user_data) {
    if (host_ptr == nullptr || fn == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const contract::EventSubscription handle = self.m_next_pod_sub_handle++;
    self.m_pod_event_subs.push_back(PodEventSub{handle, event_type_id, fn, user_data});
    return handle;
}

void GameHost::CbUnsubscribeEvent(void* host_ptr, contract::EventSubscription handle) {
    if (host_ptr == nullptr || handle == 0u) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    std::erase_if(self.m_pod_event_subs, [handle](const PodEventSub& s) { return s.handle == handle; });
}

u64 GameHost::CbFrameIndex(void* host_ptr) {
    if (host_ptr == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_world.Memory().FrameBuffers().FrameIndex();
}

u64 GameHost::CbRngNextU64(void* host_ptr, u64 stream_id) {
    if (host_ptr == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    if (self.m_rng == nullptr) return 0u;
    const StrID id = stream_id != 0u ? StrID{stream_id} : core::RNGHub::kStreamBattle;
    return self.m_rng->Stream(id).NextU64();
}

void GameHost::OnPodBoundaryEvent(const PodBoundaryEvent& ev) {
    // Snapshot count so re-entrant subscribe/unsubscribe during dispatch stays safe.
    const std::vector<PodEventSub> snapshot = m_pod_event_subs;
    const void* data = ev.payload.empty() ? nullptr : ev.payload.data();
    const usize size = ev.payload.size();
    for (const PodEventSub& sub : snapshot) {
        if (sub.type_id == ev.type_id && sub.fn != nullptr) {
            sub.fn(ev.type_id, data, size, sub.user_data);
        }
    }
}

} // namespace sim
