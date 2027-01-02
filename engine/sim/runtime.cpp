#include <engine/core/bytes.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/identity.hpp>
#include <engine/sim/input_frame.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/runtime.hpp>

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace sim {

SimRuntime::SimRuntime()
    : m_memory(core::MemoryContextConfig{
          .frame_reserve_bytes = core::kDefaultFrameReservePerBuffer * ENGINE_SIM_ARENA_SCALE,
          .scene_reserve_bytes = core::kDefaultAreaReserveBytes * ENGINE_SIM_ARENA_SCALE,
      }) {}

SimRuntime::~SimRuntime() = default;

void SimRuntime::BeginFrame(f64 dt, bool decommit_excess) {
    m_memory.BeginFrame(decommit_excess);
    m_event_bus.Trigger<FrameBeginEvent>(FrameBeginEvent{m_memory.FrameBuffers().FrameIndex(), dt});
}

void SimRuntime::EndFrame() {
    const usize used = m_memory.FrameBuffers().Current().Used();
    m_event_bus.Trigger<FrameEndEvent>(FrameEndEvent{m_memory.FrameBuffers().FrameIndex(), used});
}

void SimRuntime::ResetScene(StrView scene_name, bool decommit_excess) {
    m_memory.ResetScene(decommit_excess);
    m_event_bus.Trigger<SceneResetEvent>(SceneResetEvent{Str{scene_name}, m_memory.SceneGeneration(), decommit_excess});
}

PhysicsWorld& SimRuntime::EnablePhysics() {
    if (!m_physics) {
        m_physics = std::make_unique<PhysicsWorld>();
    }
    return *m_physics;
}

void SimRuntime::Tick(f64 dt) {
    m_scheduler.Tick(dt, &m_event_bus.Queue());
    m_event_bus.Flush();
}

void CachedResourceIndex::Reset() noexcept {
    by_id.clear();
    lru.clear();
    head = kInvalid;
    tail = kInvalid;
    bytes_used = 0u;
}

void CachedResourceIndex::Unlink(u32 idx) noexcept {
    const u32 p = lru[idx].prev;
    const u32 n = lru[idx].next;
    if (p != kInvalid) {
        lru[p].next = n;
    } else {
        head = n;
    }
    if (n != kInvalid) {
        lru[n].prev = p;
    } else {
        tail = p;
    }
    lru[idx].prev = kInvalid;
    lru[idx].next = kInvalid;
}

void CachedResourceIndex::PushFront(u32 idx) noexcept {
    lru[idx].prev = kInvalid;
    lru[idx].next = head;
    if (head != kInvalid) {
        lru[head].prev = idx;
    } else {
        tail = idx;
    }
    head = idx;
}

void CachedResourceIndex::Touch(u32 idx) noexcept {
    if (idx >= lru.size() || head == idx) return;
    Unlink(idx);
    PushFront(idx);
}

core::i16 CanonicalInputFrame::QuantizeAxis(core::f32 value) noexcept {
    if (!std::isfinite(value)) return 0;
    const core::f32 clamped = std::clamp(value, -1.0f, 1.0f);
    const auto rounded = static_cast<core::i64>(std::llround(clamped * kAxisScaleF32));
    return static_cast<core::i16>(
        std::clamp<core::i64>(rounded, -static_cast<core::i64>(kAxisScale), static_cast<core::i64>(kAxisScale)));
}

void EncodeInputFrame(const CanonicalInputFrame& frame, std::vector<core::byte>& out) {
    core::AppendLe(out, frame.tick);
    core::AppendLe(out, frame.peer_mask);
    core::AppendLe(out, frame.held_mask);
    core::AppendLe(out, frame.pressed_edges);
    core::AppendLe(out, static_cast<core::u16>(frame.move_x));
    core::AppendLe(out, static_cast<core::u16>(frame.move_y));
    core::AppendLe(out, static_cast<core::u16>(frame.cam_yaw));
    core::AppendLe(out, static_cast<core::u16>(frame.cam_pitch));
    core::AppendLe(out, frame.repeat_phase);
    const auto actions = frame.GuiActions();
    core::AppendLe(out, static_cast<core::u32>(actions.size()));
    for (const ModGuiAction& act : actions) {
        core::AppendLe(out, act.element_id);
        core::AppendLe(out, act.action_kind);
        core::AppendLe(out, static_cast<core::u32>(act.value_i32));
        core::AppendLe(out, act.flags);
    }
}

bool DecodeInputFrame(core::ByteSpan encoded, CanonicalInputFrame& out) noexcept {
    constexpr core::usize kGuiActionWireBytes = sizeof(core::u64) + (3u * sizeof(core::u32));
    core::ByteReader reader(encoded);
    const auto tick = reader.Le<core::u64>();
    const auto peer_mask = reader.Le<core::u32>();
    const auto held_mask = reader.Le<core::u32>();
    const auto pressed_edges = reader.Le<core::u32>();
    const auto move_x = reader.Le<core::u16>();
    const auto move_y = reader.Le<core::u16>();
    const auto cam_yaw = reader.Le<core::u16>();
    const auto cam_pitch = reader.Le<core::u16>();
    const auto repeat_phase = reader.Le<core::u8>();
    const auto action_count = reader.Le<core::u32>();
    if (!tick || !peer_mask || !held_mask || !pressed_edges || !move_x || !move_y || !cam_yaw || !cam_pitch ||
        !repeat_phase || !action_count ||
        static_cast<core::usize>(*action_count) > (reader.Remaining() / kGuiActionWireBytes)) {
        return false;
    }

    CanonicalInputFrame parsed{};
    parsed.tick = *tick;
    parsed.peer_mask = *peer_mask;
    parsed.held_mask = *held_mask;
    parsed.pressed_edges = *pressed_edges;
    parsed.move_x = static_cast<core::i16>(*move_x);
    parsed.move_y = static_cast<core::i16>(*move_y);
    parsed.cam_yaw = static_cast<core::i16>(*cam_yaw);
    parsed.cam_pitch = static_cast<core::i16>(*cam_pitch);
    parsed.repeat_phase = *repeat_phase;

    for (core::u32 i = 0u; i < *action_count; ++i) {
        const auto elem = reader.Le<core::u64>();
        const auto kind = reader.Le<core::u32>();
        const auto val = reader.Le<core::u32>();
        const auto flags = reader.Le<core::u32>();
        if (!elem || !kind || !val || !flags) return false;
        (void)parsed.PushGuiAction(ModGuiAction{
            .element_id = *elem,
            .action_kind = *kind,
            .value_i32 = static_cast<core::i32>(*val),
            .flags = *flags,
        });
    }
    if (reader.Remaining() != 0u) return false;
    out = parsed;
    return true;
}

namespace internal {

void AppendLengthPrefixed(std::vector<core::byte>& out, core::StrView text) {
    core::AppendLe(out, static_cast<core::u64>(text.size()));
    const auto raw = std::as_bytes(std::span{text.data(), text.size()});
    out.insert(out.end(), raw.begin(), raw.end());
}

} // namespace internal

namespace {

void AppendDigest(std::vector<core::byte>& out, const core::SHA256Digest& digest) {
    const auto raw = std::as_bytes(std::span{digest});
    out.insert(out.end(), raw.begin(), raw.end());
}

} // namespace

SimulationIdentity ComputeSimulationIdentity(core::Span<const PackIdentityEntry> ordered_packs,
                                             const core::SHA256Digest& startup_settings_digest,
                                             const core::SHA256Digest& runtime_global_settings_digest,
                                             const core::SHA256Digest& frozen_registry_digest) {
    constexpr core::StrView kDomainTag = "sim.identity.canonical";
    constexpr core::usize kFixedDigestCount = 3u;
    constexpr core::usize kPackRecordOverhead = sizeof(core::u64) * 2u + core::kSha256DigestSize;

    std::vector<core::byte> payload{};
    payload.reserve(kDomainTag.size() + sizeof(core::u64) * 2u + (ordered_packs.size() * kPackRecordOverhead) +
                    (kFixedDigestCount * core::kSha256DigestSize));

    internal::AppendLengthPrefixed(payload, kDomainTag);
    core::AppendLe(payload, static_cast<core::u64>(ordered_packs.size()));
    for (core::usize i = 0u; i < ordered_packs.size(); ++i) {
        core::AppendLe(payload, static_cast<core::u64>(i));
        internal::AppendLengthPrefixed(payload, ordered_packs[i].id);
        AppendDigest(payload, ordered_packs[i].sha256);
    }
    AppendDigest(payload, startup_settings_digest);
    AppendDigest(payload, runtime_global_settings_digest);
    AppendDigest(payload, frozen_registry_digest);

    return SimulationIdentity{.digest = core::Sha256(core::ByteSpan{payload})};
}

SimulationIdentity ComputeSimulationIdentity(core::Span<const PackIdentityEntry> ordered_packs,
                                             core::ByteSpan startup_settings_bytes,
                                             core::ByteSpan runtime_global_settings_bytes,
                                             core::ByteSpan frozen_registry_bytes) {
    return ComputeSimulationIdentity(ordered_packs, core::Sha256(startup_settings_bytes),
                                     core::Sha256(runtime_global_settings_bytes), core::Sha256(frozen_registry_bytes));
}

} // namespace sim
