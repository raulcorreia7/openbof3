#include <engine/core/log/log.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/sim/game_host.hpp>

#include <ankerl/unordered_dense.h>
#include <cstring>
#include <mutex>

namespace sim {

namespace internal {
[[nodiscard]] bool BufferStagedPodEvent(const GameHost* host, PodBoundaryEvent&& ev);
[[nodiscard]] bool IsStagingHost(const GameHost* host) noexcept;

namespace {

struct HostRewindBinding {
    const SimRuntime* runtime = nullptr;
    core::RNGHub* rng = nullptr;
    bool has_frame_override = false;
    u64 logical_frame_base = 0u;
    u64 arena_frame_base = 0u;
};

struct HostBindingTable {
    std::mutex mutex{};
    ankerl::unordered_dense::map<const GameHost*, HostRewindBinding> entries{};
};

HostBindingTable& Bindings() noexcept {
    static HostBindingTable table{};
    return table;
}

void ObserveHostRng(const GameHost& host, core::RNGHub* rng) {
    auto& table = Bindings();
    const std::scoped_lock lock{table.mutex};
    auto& slot = table.entries[&host];
    if (slot.runtime != &host.Runtime()) {
        slot = HostRewindBinding{.runtime = &host.Runtime(), .rng = rng};
    } else {
        slot.rng = rng;
    }
}

} // namespace

[[nodiscard]] core::RNGHub* LookupObservedHostRng(const GameHost* host) noexcept {
    if (host == nullptr) return nullptr;
    auto& table = Bindings();
    const std::scoped_lock lock{table.mutex};
    const auto it = table.entries.find(host);
    if (it == table.entries.end() || it->second.runtime != &host->Runtime()) return nullptr;
    return it->second.rng;
}

void SetLogicalFrameIndex(const GameHost& host, u64 frame_index) {
    const u64 arena_frame = host.Runtime().Memory().FrameBuffers().FrameIndex();
    auto& table = Bindings();
    const std::scoped_lock lock{table.mutex};
    auto& slot = table.entries[&host];
    if (slot.runtime != &host.Runtime()) {
        slot = HostRewindBinding{.runtime = &host.Runtime()};
    }
    slot.has_frame_override = true;
    slot.logical_frame_base = frame_index;
    slot.arena_frame_base = arena_frame;
}

} // namespace internal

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

bool GameHost::CbRegisterModuleSystem(void* host_ptr, u8 phase_raw, cstr system_id, contract::SimSystemFn fn,
                                      void* user_data, i32 priority) {
    if (host_ptr == nullptr || system_id == nullptr || system_id[0] == '\0' || fn == nullptr ||
        phase_raw >= static_cast<u8>(SimPhase::Count)) {
        return false;
    }
    auto& self = *static_cast<GameHost*>(host_ptr);
    const StrID sys_id{StrView{system_id}};
    const auto phase = static_cast<SimPhase>(phase_raw);

    const bool registered = self.m_runtime.Scheduler().TryRegisterSystem(
        phase, sys_id, [fn, user_data](f64 dt) { fn(dt, user_data); }, priority);
    if (!registered) return false;

    self.m_registered_systems.push_back(sys_id);
    return true;
}

void* GameHost::CbFrameAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_runtime.Memory().FrameAlloc(size, align);
}

void* GameHost::CbSceneAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    auto& self = *static_cast<GameHost*>(host_ptr);
    return self.m_runtime.Memory().SceneAlloc(size, align);
}

void GameHost::CbSceneReset(void* host_ptr, cstr scene_name, bool decommit_excess) {
    if (host_ptr == nullptr) return;
    auto& self = *static_cast<GameHost*>(host_ptr);
    self.m_runtime.ResetScene(scene_name != nullptr ? StrView{scene_name} : StrView{}, decommit_excess);
}

void* GameHost::CbTlsfAlloc(void* host_ptr, usize size, usize align) {
    if (host_ptr == nullptr) return nullptr;
    return core::HeapAlloc(size, align);
}

void GameHost::CbTlsfFree(void* host_ptr, void* ptr) {
    if (host_ptr == nullptr) return;
    core::HeapFree(ptr);
}

bool GameHost::CbMemoryTelemetry(void* host_ptr, contract::MemoryStats* out_telemetry) {
    if (host_ptr == nullptr || out_telemetry == nullptr) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    const core::MemoryTelemetry t = self.m_runtime.Memory().Telemetry();
    out_telemetry->frame_index = t.frame_index;
    out_telemetry->frame_used = t.frame_used;
    out_telemetry->frame_committed = t.frame_committed;
    out_telemetry->frame_high_water = t.frame_high_water;
    out_telemetry->previous_frame_used = t.previous_frame_used;
    out_telemetry->scene_generation = t.scene_generation;
    out_telemetry->scene_used = t.scene_used;
    out_telemetry->scene_committed = t.scene_committed;
    out_telemetry->scene_high_water = t.scene_high_water;
    out_telemetry->tlsf_used = 0u;
    out_telemetry->tlsf_capacity = 0u;
    out_telemetry->tlsf_live_blocks = 0u;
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
    PodBoundaryEvent ev = MakePodBoundaryEvent(event_type_id, payload, payload_size);
    if (internal::IsStagingHost(&self)) {
        return internal::BufferStagedPodEvent(&self, std::move(ev));
    }
    self.m_runtime.EventsBus().Emit<PodBoundaryEvent>(std::move(ev));
    return true;
}

bool GameHost::CbTriggerEvent(void* host_ptr, u64 event_type_id, const void* payload, usize payload_size) {
    if (host_ptr == nullptr || (payload_size > 0 && payload == nullptr)) return false;
    auto& self = *static_cast<GameHost*>(host_ptr);
    if (internal::IsStagingHost(&self)) return false;
    const PodBoundaryEvent ev = MakePodBoundaryEvent(event_type_id, payload, payload_size);
    self.m_runtime.EventsBus().Trigger<PodBoundaryEvent>(ev);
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
    internal::ObserveHostRng(self, self.m_rng);
    const u64 arena_frame = self.m_runtime.Memory().FrameBuffers().FrameIndex();
    auto& table = internal::Bindings();
    const std::scoped_lock lock{table.mutex};
    const auto it = table.entries.find(&self);
    if (it != table.entries.end() && it->second.runtime == &self.m_runtime && it->second.has_frame_override) {
        const u64 delta = arena_frame >= it->second.arena_frame_base ? (arena_frame - it->second.arena_frame_base) : 0u;
        return it->second.logical_frame_base + delta;
    }
    return arena_frame;
}

u64 GameHost::CbRngNextU64(void* host_ptr, u64 stream_id) {
    if (host_ptr == nullptr) return 0u;
    auto& self = *static_cast<GameHost*>(host_ptr);
    internal::ObserveHostRng(self, self.m_rng);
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
