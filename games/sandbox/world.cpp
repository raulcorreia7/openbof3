#include "world.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <span>

namespace sandbox {
namespace {

constexpr core::f32 kPlayerRadius = 0.028f;
constexpr core::f32 kDroneRadius = 0.024f;
constexpr core::f32 kOrbRadius = 0.018f;
constexpr core::f32 kSpawnMargin = 0.08f;
constexpr core::f32 kDroneOriginX = 0.18f;
constexpr core::f32 kDroneSpanX = 0.64f;
constexpr core::f32 kDroneOriginY = 0.22f;
constexpr core::f32 kDroneSpanY = 0.56f;
constexpr core::f32 kDroneSpeedYScale = 0.7f;
constexpr core::f64 kMaxFrameDt = 0.05;
constexpr core::f64 kStepEpsilon = 1e-9;
constexpr core::u32 kMaxSubsteps = 4u;
constexpr core::u64 kFnvOffset = 14695981039346656037ULL;
constexpr core::u64 kFnvPrime = 1099511628211ULL;
constexpr core::usize kFormatScratchBytes = 32u;
constexpr core::u32 kXorShiftA = 12u;
constexpr core::u32 kXorShiftB = 25u;
constexpr core::u32 kXorShiftC = 27u;
constexpr core::u32 kXorShiftRight = 40u;
constexpr core::u64 kXorShiftMul = 2685821657736338717ULL;
constexpr core::u64 kUnitMantissaMask = 0xFFFFFFULL;
constexpr core::f32 kArenaInset = 0.02f;
constexpr core::f32 kArenaExtent = 0.96f;
constexpr core::u32 kLayerBackdrop = 0u;
constexpr core::u32 kLayerOrb = 1u;
constexpr core::u32 kLayerDrone = 2u;
constexpr core::u32 kLayerPlayer = 3u;
constexpr core::u32 kLayerHudLabel = 10u;
constexpr core::f32 kHudLabelPos = 0.03f;
constexpr core::f32 kHudLabelHeight = 0.03f;
constexpr core::usize kCounterTickIdx = 0u;
constexpr core::usize kCounterScoreIdx = 1u;
constexpr core::usize kCounterOrbsIdx = 2u;
constexpr core::usize kCounterHitsIdx = 3u;
constexpr openbof::ColorRGBA kClearColor{0.02f, 0.04f, 0.08f, 1.0f};
constexpr openbof::ColorRGBA kBackdropColor{0.06f, 0.10f, 0.16f, 1.0f};
constexpr openbof::ColorRGBA kOrbColor{0.98f, 0.82f, 0.22f, 1.0f};
constexpr openbof::ColorRGBA kDroneColor{0.92f, 0.26f, 0.34f, 1.0f};
constexpr openbof::ColorRGBA kPlayerColor{0.20f, 0.88f, 0.96f, 1.0f};
constexpr openbof::ColorRGBA kHudTextColor{0.95f, 0.97f, 1.0f, 1.0f};

core::u64 HashBytes(const void* data, core::usize size, core::u64 seed = kFnvOffset) noexcept {
    const auto* bytes = static_cast<const core::u8*>(data);
    core::u64 h = seed;
    for (core::usize i = 0u; i < size; ++i) {
        h ^= static_cast<core::u64>(bytes[i]);
        h *= kFnvPrime;
    }
    return h;
}

template <typename T> core::u64 HashPod(const T& value, core::u64 seed) noexcept {
    return HashBytes(&value, sizeof(T), seed);
}

bool IsFiniteInRange(core::f32 value, core::f32 lo, core::f32 hi) noexcept {
    return std::isfinite(value) && value >= lo && value <= hi;
}

bool Overlaps(const Transform2D& a, const Transform2D& b) noexcept {
    const core::f32 dx = a.x - b.x;
    const core::f32 dy = a.y - b.y;
    const core::f32 sum = a.radius + b.radius;
    return (dx * dx + dy * dy) <= (sum * sum);
}

[[nodiscard]] std::pair<core::f32, core::f32> ComputePlayerMove(const openbof::GameInput& input) noexcept {
    core::f32 move_x = IsFiniteInRange(input.move_x, -1.0f, 1.0f) ? input.move_x : 0.0f;
    core::f32 move_y = IsFiniteInRange(input.move_y, -1.0f, 1.0f) ? input.move_y : 0.0f;
    if (move_x == 0.0f) {
        if ((input.held_mask & openbof::kInputLeft) != 0u) move_x -= 1.0f;
        if ((input.held_mask & openbof::kInputRight) != 0u) move_x += 1.0f;
    }
    if (move_y == 0.0f) {
        if ((input.held_mask & openbof::kInputUp) != 0u) move_y -= 1.0f;
        if ((input.held_mask & openbof::kInputDown) != 0u) move_y += 1.0f;
    }
    const core::f32 len_sq = move_x * move_x + move_y * move_y;
    if (len_sq > 1.0f) {
        const core::f32 inv_len = 1.0f / std::sqrt(len_sq);
        move_x *= inv_len;
        move_y *= inv_len;
    }
    return {move_x, move_y};
}

void BounceAxis(core::f32& pos, core::f32& vel, core::f32 radius) noexcept {
    if (pos < radius) {
        pos = radius;
        if (vel < 0.0f) vel = -vel;
    } else if (pos > 1.0f - radius) {
        pos = 1.0f - radius;
        if (vel > 0.0f) vel = -vel;
    }
}

void FormatStatusLabel(std::span<char> buf, bool paused, core::u64 score) noexcept {
    const std::string_view prefix = paused ? "SBX P:" : "SBX S:";
    core::usize pos = std::min(prefix.size(), buf.size() - 1u);
    std::memcpy(buf.data(), prefix.data(), pos);
    std::array<char, kFormatScratchBytes> tmp{};
    const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), score);
    if (ec == std::errc{}) {
        const auto digits = static_cast<core::usize>(ptr - tmp.data());
        const core::usize copy_len = std::min(digits, buf.size() - 1u - pos);
        std::memcpy(buf.data() + pos, tmp.data(), copy_len);
        pos += copy_len;
    }
    buf[pos] = '\0';
}

core::usize AppendQuad(std::span<openbof::Quad2D> quads, core::usize count, core::f32 x, core::f32 y, core::f32 w,
                       core::f32 h, openbof::ColorRGBA color, core::u32 layer) noexcept {
    if (count < quads.size()) {
        quads[count++] = openbof::Quad2D{x, y, w, h, color, layer};
    }
    return count;
}

} // namespace

bool SandboxWorld::Load(const openbof::HostServiceTable* services, bool is_reload) {
    if (!openbof::ValidateServicesABI(services)) return false;
    Reset();
    if (is_reload) ++m_hot_reloads;
    if (services->log_write != nullptr && services->log_should_emit != nullptr &&
        services->log_should_emit(openbof::kLogChannelGame, openbof::kLogLevelInfo)) {
        services->log_write(openbof::kLogChannelGame, openbof::kLogLevelInfo, "games/sandbox/world.cpp", 0u,
                            is_reload ? "sandbox module reloaded" : "sandbox module loaded");
    }
    return true;
}

void SandboxWorld::Quiesce(const openbof::HostServiceTable*, bool) {}

void SandboxWorld::Unload(const openbof::HostServiceTable*, bool) {
    m_registry.clear();
    m_player = entt::null;
    m_drones.fill(entt::null);
    m_orbs.fill(entt::null);
    m_drone_count = 0u;
    m_orb_count = 0u;
}

entt::entity SandboxWorld::SpawnEntity(const SnapshotEntity& data) {
    const entt::entity entity = m_registry.create();
    m_registry.emplace<Transform2D>(entity, data.transform);
    m_registry.emplace<Velocity2D>(entity, data.velocity);
    m_registry.emplace<EntityState>(entity, data.state);
    return entity;
}

void SandboxWorld::Reset() {
    m_registry.clear();
    m_drones.fill(entt::null);
    m_orbs.fill(entt::null);
    m_tick = 0u;
    m_accumulator = 0.0;
    m_score = 0u;
    m_orbs_collected = 0u;
    m_hits = 0u;
    m_player_speed = kDefaultPlayerSpeed;
    m_rng_state = kDefaultRngSeed;
    m_paused = false;

    const SnapshotEntity player_init{
        Transform2D{0.5f, 0.5f, kPlayerRadius},
        Velocity2D{0.0f, 0.0f},
        EntityState{EntityRole::Player, 1u, 0u, 0u},
    };
    m_player = SpawnEntity(player_init);

    m_drone_count = kDefaultDroneCount;
    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const core::f32 phase = static_cast<core::f32>(i + 1u) / static_cast<core::f32>(m_drone_count + 1u);
        const core::f32 dir = (i % 2u == 0u) ? 1.0f : -1.0f;
        const SnapshotEntity drone_init{
            Transform2D{kDroneOriginX + kDroneSpanX * phase, kDroneOriginY + kDroneSpanY * (1.0f - phase),
                        kDroneRadius},
            Velocity2D{kDefaultDroneSpeed * dir, kDefaultDroneSpeed * (kDroneSpeedYScale * -dir)},
            EntityState{EntityRole::Drone, 1u, 0u, 0u},
        };
        m_drones[i] = SpawnEntity(drone_init);
    }

    m_orb_count = kDefaultOrbCount;
    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const core::f32 ox = kSpawnMargin + (1.0f - 2.0f * kSpawnMargin) * NextUnitFloat();
        const core::f32 oy = kSpawnMargin + (1.0f - 2.0f * kSpawnMargin) * NextUnitFloat();
        const SnapshotEntity orb_init{
            Transform2D{ox, oy, kOrbRadius},
            Velocity2D{0.0f, 0.0f},
            EntityState{EntityRole::Orb, 1u, 0u, kOrbBasePoints},
        };
        m_orbs[i] = SpawnEntity(orb_init);
    }
}

core::f32 SandboxWorld::NextUnitFloat() noexcept {
    core::u64 x = m_rng_state;
    if (x == 0u) x = kDefaultRngSeed;
    x ^= x >> kXorShiftA;
    x ^= x << kXorShiftB;
    x ^= x >> kXorShiftC;
    m_rng_state = x;
    const core::u64 mixed = x * kXorShiftMul;
    constexpr core::f32 kInv24 = 1.0f / 16777216.0f;
    return static_cast<core::f32>((mixed >> kXorShiftRight) & kUnitMantissaMask) * kInv24;
}

void SandboxWorld::StepFixed(const openbof::GameInput& input) noexcept {
    if (m_paused || !m_registry.valid(m_player)) return;

    const auto dt = static_cast<core::f32>(kFixedStepDt);
    auto& player_tf = m_registry.get<Transform2D>(m_player);
    auto& player_vel = m_registry.get<Velocity2D>(m_player);

    const auto [move_x, move_y] = ComputePlayerMove(input);
    player_vel.vx = move_x * m_player_speed;
    player_vel.vy = move_y * m_player_speed;
    player_tf.x = std::clamp(player_tf.x + player_vel.vx * dt, player_tf.radius, 1.0f - player_tf.radius);
    player_tf.y = std::clamp(player_tf.y + player_vel.vy * dt, player_tf.radius, 1.0f - player_tf.radius);

    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const entt::entity e = m_drones[i];
        if (!m_registry.valid(e)) continue;
        auto& tf = m_registry.get<Transform2D>(e);
        auto& vel = m_registry.get<Velocity2D>(e);
        tf.x += vel.vx * dt;
        tf.y += vel.vy * dt;
        BounceAxis(tf.x, vel.vx, tf.radius);
        BounceAxis(tf.y, vel.vy, tf.radius);
        if (Overlaps(player_tf, tf)) {
            ++m_hits;
            vel.vx = -vel.vx;
            vel.vy = -vel.vy;
            tf.x = std::clamp(tf.x + vel.vx * dt * 2.0f, tf.radius, 1.0f - tf.radius);
            tf.y = std::clamp(tf.y + vel.vy * dt * 2.0f, tf.radius, 1.0f - tf.radius);
        }
    }

    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const entt::entity e = m_orbs[i];
        if (!m_registry.valid(e)) continue;
        auto& tf = m_registry.get<Transform2D>(e);
        auto& st = m_registry.get<EntityState>(e);
        if (st.active == 0u) {
            if (st.respawn_ticks > 0u) --st.respawn_ticks;
            if (st.respawn_ticks == 0u) {
                tf.x = kSpawnMargin + (1.0f - 2.0f * kSpawnMargin) * NextUnitFloat();
                tf.y = kSpawnMargin + (1.0f - 2.0f * kSpawnMargin) * NextUnitFloat();
                st.active = 1u;
            }
            continue;
        }
        if (Overlaps(player_tf, tf)) {
            st.active = 0u;
            st.respawn_ticks = kOrbRespawnTicks;
            m_score += st.points;
            ++m_orbs_collected;
        }
    }

    ++m_tick;
}

void SandboxWorld::Tick(const openbof::HostServiceTable* services, core::f64 dt) {
    openbof::GameInput input{};
    if (services != nullptr && services->read_input != nullptr) {
        (void)services->read_input(services->host, &input);
    }
    if ((input.pressed_mask & openbof::kInputMenu) != 0u) m_paused = !m_paused;

    const core::f64 clamped_dt = std::clamp(std::isfinite(dt) ? dt : 0.0, 0.0, kMaxFrameDt);
    m_accumulator += clamped_dt;
    core::u32 substeps = 0u;
    while (m_accumulator + kStepEpsilon >= kFixedStepDt && substeps < kMaxSubsteps) {
        m_accumulator = std::max(0.0, m_accumulator - kFixedStepDt);
        StepFixed(input);
        ++substeps;
    }
}

void SandboxWorld::RenderExtract(const openbof::HostServiceTable* services, core::f64) {
    if (services == nullptr || !openbof::SupportsPlay(services)) return;
    openbof::GameInput input{};
    if (!services->read_input(services->host, &input) || input.width == 0u || input.height == 0u) return;

    core::usize quad_count =
        AppendQuad(m_quads, 0u, kArenaInset, kArenaInset, kArenaExtent, kArenaExtent, kBackdropColor, kLayerBackdrop);
    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const entt::entity e = m_orbs[i];
        if (!m_registry.valid(e) || m_registry.get<EntityState>(e).active == 0u) continue;
        const auto& tf = m_registry.get<Transform2D>(e);
        quad_count = AppendQuad(m_quads, quad_count, tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f,
                                tf.radius * 2.0f, kOrbColor, kLayerOrb);
    }
    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const entt::entity e = m_drones[i];
        if (!m_registry.valid(e)) continue;
        const auto& tf = m_registry.get<Transform2D>(e);
        quad_count = AppendQuad(m_quads, quad_count, tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f,
                                tf.radius * 2.0f, kDroneColor, kLayerDrone);
    }
    if (m_registry.valid(m_player)) {
        const auto& tf = m_registry.get<Transform2D>(m_player);
        quad_count = AppendQuad(m_quads, quad_count, tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f,
                                tf.radius * 2.0f, kPlayerColor, kLayerPlayer);
    }

    const openbof::DrawList2D draw_list{kClearColor, m_quads.data(), quad_count};
    (void)services->draw_2d(services->host, &draw_list);

    if (!openbof::SupportsFrameHUD(services)) return;
    FormatStatusLabel(m_status_buf, m_paused, m_score);
    m_labels[0] = openbof::Label2D{kHudLabelPos,        kHudLabelPos,  kHudLabelHeight,
                                   m_status_buf.data(), kHudTextColor, kLayerHudLabel};
    m_counters[kCounterTickIdx] = openbof::HudCounter{"tick", static_cast<core::usize>(m_tick)};
    m_counters[kCounterScoreIdx] = openbof::HudCounter{"score", static_cast<core::usize>(m_score)};
    m_counters[kCounterOrbsIdx] = openbof::HudCounter{"orbs", static_cast<core::usize>(m_orbs_collected)};
    m_counters[kCounterHitsIdx] = openbof::HudCounter{"hits", static_cast<core::usize>(m_hits)};

    const auto player_pos = m_registry.valid(m_player) ? m_registry.get<Transform2D>(m_player) : Transform2D{};
    const openbof::FrameHUD hud{nullptr,
                                0u,
                                m_labels.data(),
                                1u,
                                m_paused ? "paused" : "sandbox",
                                m_status_buf.data(),
                                "sandbox_arena",
                                player_pos.x,
                                player_pos.y,
                                0.0f,
                                m_counters.data(),
                                m_counters.size()};
    (void)services->submit_hud(services->host, &hud);
}

core::u64 SandboxWorld::StateHash() const noexcept {
    core::u64 h = kFnvOffset;
    h = HashPod(m_tick, h);
    h = HashPod(m_score, h);
    h = HashPod(m_orbs_collected, h);
    h = HashPod(m_hits, h);
    h = HashPod(m_player_speed, h);
    h = HashPod(m_rng_state, h);
    h = HashPod(m_paused, h);

    const auto hash_entity = [&](entt::entity e) {
        if (!m_registry.valid(e)) return;
        h = HashPod(m_registry.get<Transform2D>(e), h);
        h = HashPod(m_registry.get<Velocity2D>(e), h);
        h = HashPod(m_registry.get<EntityState>(e), h);
    };
    hash_entity(m_player);
    for (core::u32 i = 0u; i < m_drone_count; ++i) hash_entity(m_drones[i]);
    for (core::u32 i = 0u; i < m_orb_count; ++i) hash_entity(m_orbs[i]);
    return h;
}

} // namespace sandbox
