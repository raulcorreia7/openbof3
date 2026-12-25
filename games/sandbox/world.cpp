#include "world.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>

namespace sandbox {

namespace {

constexpr core::f32 kPlayerRadius = 0.028f;
constexpr core::f32 kDroneRadius = 0.024f;
constexpr core::f32 kOrbRadius = 0.018f;
constexpr core::f32 kMinEntityRadius = 0.001f;
constexpr core::f32 kMaxEntityRadius = 0.25f;
constexpr core::f32 kMaxEntitySpeed = 10.0f;
constexpr core::f32 kMinPlayerSpeed = 0.05f;
constexpr core::f32 kMaxPlayerSpeed = 2.50f;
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
constexpr int kFloatPrecision = 4;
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

core::u64 ComputeSnapshotChecksum(const SnapshotRecord& record) noexcept {
    const auto* base = reinterpret_cast<const core::u8*>(&record);
    const core::usize payload_offset = offsetof(SnapshotRecord, tick);
    return HashBytes(base + payload_offset, sizeof(SnapshotRecord) - payload_offset);
}

bool IsFiniteInRange(core::f32 value, core::f32 lo, core::f32 hi) noexcept {
    return std::isfinite(value) && value >= lo && value <= hi;
}

bool ValidateEntity(const SnapshotEntity& entity) noexcept {
    return IsFiniteInRange(entity.transform.x, 0.0f, 1.0f) && IsFiniteInRange(entity.transform.y, 0.0f, 1.0f) &&
           IsFiniteInRange(entity.transform.radius, kMinEntityRadius, kMaxEntityRadius) &&
           IsFiniteInRange(entity.velocity.vx, -kMaxEntitySpeed, kMaxEntitySpeed) &&
           IsFiniteInRange(entity.velocity.vy, -kMaxEntitySpeed, kMaxEntitySpeed);
}

struct BufferWriter {
    char* data{nullptr};
    core::usize capacity{0u};
    core::usize written{0u};

    void Append(std::string_view text) noexcept {
        if (data != nullptr && written < capacity) {
            const core::usize avail = capacity - written;
            const core::usize copy_len = std::min(avail, text.size());
            if (copy_len > 0u) {
                std::memcpy(data + written, text.data(), copy_len);
            }
        }
        written += text.size();
    }

    void AppendU64(core::u64 value) noexcept {
        std::array<char, kFormatScratchBytes> tmp{};
        const auto [ptr, ec] = std::to_chars(tmp.data(), tmp.data() + tmp.size(), value);
        if (ec == std::errc{}) {
            Append(std::string_view{tmp.data(), static_cast<core::usize>(ptr - tmp.data())});
        }
    }

    void AppendF32(core::f32 value) noexcept {
        std::array<char, kFormatScratchBytes> tmp{};
        const auto [ptr, ec] =
            std::to_chars(tmp.data(), tmp.data() + tmp.size(), value, std::chars_format::fixed, kFloatPrecision);
        if (ec == std::errc{}) {
            Append(std::string_view{tmp.data(), static_cast<core::usize>(ptr - tmp.data())});
        }
    }

    void AppendBool(bool value) noexcept { Append(value ? "true" : "false"); }
};

std::string_view TrimLeft(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    return sv;
}

std::string_view NextToken(std::string_view& rest) noexcept {
    rest = TrimLeft(rest);
    const core::usize sep = rest.find_first_of(" \t\r\n");
    if (sep == std::string_view::npos) {
        const std::string_view tok = rest;
        rest = {};
        return tok;
    }
    const std::string_view tok = rest.substr(0u, sep);
    rest.remove_prefix(sep);
    return tok;
}

bool ParseU32(std::string_view token, core::u32& out) noexcept {
    if (token.empty()) return false;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), out);
    return ec == std::errc{} && ptr == token.data() + token.size();
}

bool ParseF32(std::string_view token, core::f32& out) noexcept {
    if (token.empty()) return false;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), out);
    return ec == std::errc{} && ptr == token.data() + token.size() && std::isfinite(out);
}

std::string_view RoleName(EntityRole role) noexcept {
    switch (role) {
    case EntityRole::Player:
        return "player";
    case EntityRole::Drone:
        return "drone";
    case EntityRole::Orb:
        return "orb";
    }
    return "unknown";
}

bool Overlaps(const Transform2D& a, const Transform2D& b) noexcept {
    const core::f32 dx = a.x - b.x;
    const core::f32 dy = a.y - b.y;
    const core::f32 sum = a.radius + b.radius;
    return (dx * dx + dy * dy) <= (sum * sum);
}

} // namespace

bool SandboxWorld::Load(const openbof::HostServiceTable* services, bool is_reload) {
    if (!openbof::ValidateServicesABI(services)) return false;
    Reset();
    if (is_reload) {
        ++m_hot_reloads;
    }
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
    // Deterministic xorshift64* (zero allocations, portable across compilers).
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

namespace {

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

} // namespace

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
    if ((input.pressed_mask & openbof::kInputMenu) != 0u) {
        m_paused = !m_paused;
    }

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

    core::usize quad_count = 0u;
    const auto push_quad = [&](core::f32 x, core::f32 y, core::f32 w, core::f32 h, openbof::ColorRGBA color,
                               core::u32 layer) {
        if (quad_count < m_quads.size()) {
            m_quads[quad_count++] = openbof::Quad2D{x, y, w, h, color, layer};
        }
    };

    // Arena backdrop & subtle grid border.
    push_quad(kArenaInset, kArenaInset, kArenaExtent, kArenaExtent, kBackdropColor, kLayerBackdrop);

    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const entt::entity e = m_orbs[i];
        if (!m_registry.valid(e)) continue;
        const auto& st = m_registry.get<EntityState>(e);
        if (st.active == 0u) continue;
        const auto& tf = m_registry.get<Transform2D>(e);
        push_quad(tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f, tf.radius * 2.0f, kOrbColor, kLayerOrb);
    }

    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const entt::entity e = m_drones[i];
        if (!m_registry.valid(e)) continue;
        const auto& tf = m_registry.get<Transform2D>(e);
        push_quad(tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f, tf.radius * 2.0f, kDroneColor, kLayerDrone);
    }

    if (m_registry.valid(m_player)) {
        const auto& tf = m_registry.get<Transform2D>(m_player);
        push_quad(tf.x - tf.radius, tf.y - tf.radius, tf.radius * 2.0f, tf.radius * 2.0f, kPlayerColor, kLayerPlayer);
    }

    const openbof::DrawList2D draw_list{kClearColor, m_quads.data(), quad_count};
    (void)services->draw_2d(services->host, &draw_list);

    if (openbof::SupportsFrameHUD(services)) {
        BufferWriter status{m_status_buf.data(), m_status_buf.size() - 1u, 0u};
        status.Append(m_paused ? "SBX P:" : "SBX S:");
        status.AppendU64(m_score);
        m_status_buf[std::min(status.written, m_status_buf.size() - 1u)] = '\0';

        m_labels[0] = openbof::Label2D{kHudLabelPos,        kHudLabelPos,  kHudLabelHeight,
                                       m_status_buf.data(), kHudTextColor, kLayerHudLabel};
        m_counters[kCounterTickIdx] = openbof::HudCounter{"tick", static_cast<core::usize>(m_tick)};
        m_counters[kCounterScoreIdx] = openbof::HudCounter{"score", static_cast<core::usize>(m_score)};
        m_counters[kCounterOrbsIdx] = openbof::HudCounter{"orbs", static_cast<core::usize>(m_orbs_collected)};
        m_counters[kCounterHitsIdx] = openbof::HudCounter{"hits", static_cast<core::usize>(m_hits)};

        const auto player_pos = m_registry.valid(m_player) ? m_registry.get<Transform2D>(m_player) : Transform2D{};
        const openbof::FrameHUD hud{
            nullptr,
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
            m_counters.size(),
        };
        (void)services->submit_hud(services->host, &hud);
    }
}

bool SandboxWorld::Serialize(const openbof::StateWriter* writer) const {
    if (writer == nullptr || writer->write == nullptr || !m_registry.valid(m_player)) return false;

    SnapshotRecord record{};
    record.magic = kSnapshotMagic;
    record.schema_version = kStateSchemaVersion;
    record.tick = m_tick;
    record.accumulator = m_accumulator;
    record.score = m_score;
    record.orbs_collected = m_orbs_collected;
    record.hits = m_hits;
    record.mod_reloads = m_mod_reloads;
    record.hot_reloads = m_hot_reloads;
    record.player_speed = m_player_speed;
    record.rng_state = m_rng_state;
    record.paused = m_paused ? 1u : 0u;
    record.drone_count = static_cast<core::u8>(m_drone_count);
    record.orb_count = static_cast<core::u8>(m_orb_count);

    record.player = SnapshotEntity{
        m_registry.get<Transform2D>(m_player),
        m_registry.get<Velocity2D>(m_player),
        m_registry.get<EntityState>(m_player),
    };
    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        const entt::entity e = m_drones[i];
        record.drones[i] = SnapshotEntity{
            m_registry.get<Transform2D>(e),
            m_registry.get<Velocity2D>(e),
            m_registry.get<EntityState>(e),
        };
    }
    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        const entt::entity e = m_orbs[i];
        record.orbs[i] = SnapshotEntity{
            m_registry.get<Transform2D>(e),
            m_registry.get<Velocity2D>(e),
            m_registry.get<EntityState>(e),
        };
    }
    record.checksum = ComputeSnapshotChecksum(record);
    return writer->write(writer->ctx, kStateSchemaVersion, &record, sizeof(record));
}

bool SandboxWorld::Deserialize(const openbof::StateView* state) {
    if (state == nullptr || state->data == nullptr || state->schema_version != kStateSchemaVersion ||
        state->size != sizeof(SnapshotRecord)) {
        return false;
    }

    SnapshotRecord record{};
    std::memcpy(&record, state->data, sizeof(record));
    if (record.magic != kSnapshotMagic || record.schema_version != kStateSchemaVersion ||
        record.checksum != ComputeSnapshotChecksum(record)) {
        return false;
    }
    if (record.drone_count > kMaxDrones || record.orb_count > kMaxOrbs ||
        !IsFiniteInRange(record.player_speed, kMinPlayerSpeed, kMaxPlayerSpeed) || !std::isfinite(record.accumulator) ||
        record.accumulator < 0.0 || record.accumulator > kMaxFrameDt || !ValidateEntity(record.player)) {
        return false;
    }
    for (core::u32 i = 0u; i < record.drone_count; ++i) {
        if (!ValidateEntity(record.drones[i])) return false;
    }
    for (core::u32 i = 0u; i < record.orb_count; ++i) {
        if (!ValidateEntity(record.orbs[i])) return false;
    }

    m_registry.clear();
    m_drones.fill(entt::null);
    m_orbs.fill(entt::null);

    m_tick = record.tick;
    m_accumulator = record.accumulator;
    m_score = record.score;
    m_orbs_collected = record.orbs_collected;
    m_hits = record.hits;
    m_mod_reloads = record.mod_reloads;
    m_hot_reloads = record.hot_reloads + 1u;
    m_player_speed = record.player_speed;
    m_rng_state = record.rng_state;
    m_paused = record.paused != 0u;
    m_drone_count = record.drone_count;
    m_orb_count = record.orb_count;

    m_player = SpawnEntity(record.player);
    for (core::u32 i = 0u; i < m_drone_count; ++i) {
        m_drones[i] = SpawnEntity(record.drones[i]);
    }
    for (core::u32 i = 0u; i < m_orb_count; ++i) {
        m_orbs[i] = SpawnEntity(record.orbs[i]);
    }
    return true;
}

bool SandboxWorld::ReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                              core::usize mod_count) {
    if (mod_count > 0u && mod_paths == nullptr) return false;
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i].utf8 == nullptr || mod_paths[i].size == 0u) return false;
    }
    ++m_mod_reloads;
    if (services != nullptr && services->log_write != nullptr && services->log_should_emit != nullptr &&
        services->log_should_emit(openbof::kLogChannelMods, openbof::kLogLevelInfo)) {
        services->log_write(openbof::kLogChannelMods, openbof::kLogLevelInfo, "games/sandbox/world.cpp", 0u,
                            "sandbox mod reload complete");
    }
    return true;
}

bool SandboxWorld::QueryDomainJson(std::string_view domain_name, char* out_json, core::usize capacity,
                                   core::usize* out_size) const {
    if (out_size == nullptr) return false;
    BufferWriter writer{out_json, capacity, 0u};

    if (domain_name.empty() || domain_name == "world" || domain_name == "sandbox") {
        writer.Append(R"({"game":"sandbox","tick":)");
        writer.AppendU64(m_tick);
        writer.Append(R"(,"score":)");
        writer.AppendU64(m_score);
        writer.Append(R"(,"orbs_collected":)");
        writer.AppendU64(m_orbs_collected);
        writer.Append(R"(,"hits":)");
        writer.AppendU64(m_hits);
        writer.Append(R"(,"paused":)");
        writer.AppendBool(m_paused);
        writer.Append(R"(,"player_speed":)");
        writer.AppendF32(m_player_speed);
        writer.Append(R"(,"entities":)");
        writer.AppendU64(1u + m_drone_count + m_orb_count);
        writer.Append(R"(,"state_hash":)");
        writer.AppendU64(StateHash());
        writer.Append("}");
        *out_size = writer.written;
        return true;
    }

    if (domain_name == "stats") {
        writer.Append(R"({"tick":)");
        writer.AppendU64(m_tick);
        writer.Append(R"(,"score":)");
        writer.AppendU64(m_score);
        writer.Append(R"(,"orbs_collected":)");
        writer.AppendU64(m_orbs_collected);
        writer.Append(R"(,"hits":)");
        writer.AppendU64(m_hits);
        writer.Append(R"(,"mod_reloads":)");
        writer.AppendU64(m_mod_reloads);
        writer.Append(R"(,"hot_reloads":)");
        writer.AppendU64(m_hot_reloads);
        writer.Append("}");
        *out_size = writer.written;
        return true;
    }

    if (domain_name == "entities") {
        writer.Append("[");
        bool first = true;
        const auto emit_entity = [&](entt::entity e) {
            if (!m_registry.valid(e)) return;
            const auto& tf = m_registry.get<Transform2D>(e);
            const auto& st = m_registry.get<EntityState>(e);
            if (!first) writer.Append(",");
            first = false;
            writer.Append(R"({"role":")");
            writer.Append(RoleName(st.role));
            writer.Append(R"(","x":)");
            writer.AppendF32(tf.x);
            writer.Append(R"(,"y":)");
            writer.AppendF32(tf.y);
            writer.Append(R"(,"active":)");
            writer.AppendBool(st.active != 0u);
            writer.Append("}");
        };
        emit_entity(m_player);
        for (core::u32 i = 0u; i < m_drone_count; ++i) emit_entity(m_drones[i]);
        for (core::u32 i = 0u; i < m_orb_count; ++i) emit_entity(m_orbs[i]);
        writer.Append("]");
        *out_size = writer.written;
        return true;
    }

    *out_size = 0u;
    return false;
}

bool SandboxWorld::ExecDevCommand(std::string_view command_line, char* out_reply, core::usize capacity,
                                  core::usize* out_size) {
    if (out_size == nullptr) return false;
    BufferWriter writer{out_reply, capacity, 0u};

    std::string_view rest = command_line;
    const std::string_view verb = NextToken(rest);
    if (verb.empty()) {
        *out_size = 0u;
        return false;
    }

    if (verb == "help") {
        writer.Append("commands: help, status, reset, pause, resume, add_score <n>, set_speed <v>, spawn_orb <x> <y>");
        *out_size = writer.written;
        return true;
    }

    if (verb == "status") {
        writer.Append("tick=");
        writer.AppendU64(m_tick);
        writer.Append(" score=");
        writer.AppendU64(m_score);
        writer.Append(" entities=");
        writer.AppendU64(1u + m_drone_count + m_orb_count);
        writer.Append(" paused=");
        writer.AppendU64(m_paused ? 1u : 0u);
        *out_size = writer.written;
        return true;
    }

    if (verb == "reset") {
        Reset();
        writer.Append("ok: reset");
        *out_size = writer.written;
        return true;
    }

    if (verb == "pause") {
        m_paused = true;
        writer.Append("ok: paused");
        *out_size = writer.written;
        return true;
    }

    if (verb == "resume") {
        m_paused = false;
        writer.Append("ok: resumed");
        *out_size = writer.written;
        return true;
    }

    if (verb == "add_score") {
        core::u32 delta = 0u;
        if (!ParseU32(NextToken(rest), delta)) {
            *out_size = 0u;
            return false;
        }
        m_score += delta;
        writer.Append("ok: score=");
        writer.AppendU64(m_score);
        *out_size = writer.written;
        return true;
    }

    if (verb == "set_speed") {
        core::f32 speed = 0.0f;
        if (!ParseF32(NextToken(rest), speed)) {
            *out_size = 0u;
            return false;
        }
        m_player_speed = std::clamp(speed, kMinPlayerSpeed, kMaxPlayerSpeed);
        writer.Append("ok: speed=");
        writer.AppendF32(m_player_speed);
        *out_size = writer.written;
        return true;
    }

    if (verb == "spawn_orb") {
        core::f32 x = 0.0f;
        core::f32 y = 0.0f;
        if (!ParseF32(NextToken(rest), x) || !ParseF32(NextToken(rest), y)) {
            *out_size = 0u;
            return false;
        }
        const core::f32 cx = std::clamp(x, kSpawnMargin, 1.0f - kSpawnMargin);
        const core::f32 cy = std::clamp(y, kSpawnMargin, 1.0f - kSpawnMargin);
        if (m_orb_count < kMaxOrbs) {
            const SnapshotEntity orb_init{
                Transform2D{cx, cy, kOrbRadius},
                Velocity2D{0.0f, 0.0f},
                EntityState{EntityRole::Orb, 1u, 0u, kOrbBasePoints},
            };
            m_orbs[m_orb_count++] = SpawnEntity(orb_init);
        } else {
            auto& tf = m_registry.get<Transform2D>(m_orbs[0]);
            auto& st = m_registry.get<EntityState>(m_orbs[0]);
            tf.x = cx;
            tf.y = cy;
            st.active = 1u;
            st.respawn_ticks = 0u;
        }
        writer.Append("ok: orb_count=");
        writer.AppendU64(m_orb_count);
        *out_size = writer.written;
        return true;
    }

    *out_size = 0u;
    return false;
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
