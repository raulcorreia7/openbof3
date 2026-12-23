#pragma once

#include <bof3/actor_motion.hpp>
#include <bof3/cell_walk.hpp>
#include <bof3/content.hpp>
#include <bof3/domain/party/field_modes.hpp>
#include <bof3/domain/party/ladder_climb.hpp>
#include <bof3/domain/party/leader_switch.hpp>
#include <bof3/systems/party.hpp>
#include <engine/base/math.hpp>

#include "camera/camera.hpp"

#include <algorithm>
#include <cmath>
#include <entt/entity/registry.hpp>
#include <vector>

namespace bof3 {

inline constexpr u64 kFieldRegenBaseHpRate = 25u;
inline constexpr u64 kFieldRegenBaseHpFlat = 800u;
inline constexpr u64 kFieldRegenBaseApRate = 20u;
inline constexpr u64 kFieldRegenBaseApFlat = 550u;
inline constexpr u64 kFieldRegenFixedPointScale = 10000u;
inline constexpr u64 kFieldRegenPercentBase = 100u;
inline constexpr i32 kFieldRegenPercentMin = -1000;
inline constexpr i32 kFieldRegenPercentMax = 1000;
inline constexpr i32 kFieldRegenLightPercent = 50;
inline constexpr i32 kFieldRegenMediumPercent = 100;
inline constexpr i32 kFieldRegenStrongPercent = 200;
inline constexpr i64 kFieldRegenHpDrainFloor = 1;
inline constexpr i64 kFieldRegenApDrainFloor = 0;

inline constexpr f32 kDefaultFollowerSpacingTiles = 1.0f;
inline constexpr f32 kDefaultRegenStepTiles = 1.0f;
inline constexpr u32 kDefaultSwitchSpinFrames = 4u;
inline constexpr f32 kDefaultPersonalRange = 1.5f;
inline constexpr f32 kDefaultWidePersonalRange = 2.0f;

enum class FieldPartyMode : u8 {
    Walk = 0,
    LeaderSwitch,
    LadderClimb,
    JumpingOff,
};

enum class FieldRegenMode : u8 {
    Off = 0,
    Light,
    Medium,
    Strong,
    Custom,
};

struct FieldRegenConfig {
    FieldRegenMode mode = FieldRegenMode::Off;
    i32 custom_percent = 0;
};

struct TrailSample {
    Vec2 position{};
    f32 height = 0.0f;
    u32 facing = 0u;
};

struct FieldMemberPose {
    Vec2 position{};
    f32 height = 0.0f;
    u32 facing = 0u;
    i32 height_units = 0;
    u64 hp_regen_acc = 0u;
    u64 ap_regen_acc = 0u;
    i32 tint_level = 0;
    bool climbing = false;
};

struct LadderClimbState {
    party_ladder::ClimbStep step = party_ladder::ClimbStep::Grab;
    party_ladder::Rules rules{};
    i32 height = 0;
    i32 bottom_height = 0;
    i32 top_height = 0;
    i32 grip = 0;
    Vec2 anchor_pos{};
    CellWalk::Fall fall_state{};
};

struct LeaderSwitchState {
    party_modes::SwitchStep step = party_modes::SwitchStep::Gather;
    u32 target_slot = 0u;
    u32 spin_timer = 0u;
    u32 spin_frames = kDefaultSwitchSpinFrames;
    u32 camera_steps = 0u;
    i32 camera_height_delta = 0;
    i32 tint_level = 0;
};

[[nodiscard]] constexpr u64 StepFixedPointPool(u64& acc, u64 step_fp, u64 scale, u64 current, u64 max_val, bool healing,
                                               u64 drain_floor) noexcept {
    if (scale == 0u || max_val == 0u || (healing && current >= max_val) || (!healing && current <= drain_floor)) {
        acc = 0u;
        return 0u;
    }
    u64 delta = (acc / scale) + (step_fp / scale);
    u64 rem = (acc % scale) + (step_fp % scale);
    if (rem >= scale) {
        ++delta;
        rem -= scale;
    }
    acc = rem;
    return std::min(delta, healing ? (max_val - current) : (current - drain_floor));
}

[[nodiscard]] constexpr bool StepPoolVital(i64& value, i64 max_val, u64& acc, u64 base_rate, u64 base_flat, u64 mag,
                                           bool healing, i64 drain_floor) noexcept {
    if (max_val <= 0) {
        acc = 0u;
        return false;
    }
    const u64 umax = static_cast<u64>(max_val);
    const u64 uval = static_cast<u64>(std::max<i64>(0, value));
    const u64 ufloor = static_cast<u64>(std::max<i64>(0, drain_floor));
    const u64 step_fp = ((umax * base_rate) + base_flat) * mag / kFieldRegenPercentBase;
    const u64 delta = StepFixedPointPool(acc, step_fp, kFieldRegenFixedPointScale, uval, umax, healing, ufloor);
    if (delta == 0u) return false;
    const i64 idelta = static_cast<i64>(delta);
    value = healing ? std::min(max_val, value + idelta) : std::max(drain_floor, value - idelta);
    return true;
}

// Uncapped party breadcrumb trail, leader switching, ladder climbing, and opt-in step regen.
class FieldPartyChain {
public:
    void Reset() noexcept;
    void ResetLeaderMotion() noexcept { m_leader_motion = m_actor_motion.reset(m_leader_motion); }
    void SyncPartySize(usize active_count, Vec2 leader_pos, f32 leader_height, u32 leader_facing);
    void RecordLeaderMove(Vec2 pos, f32 height, u32 facing, f32 spacing_tiles = kDefaultFollowerSpacingTiles);

    [[nodiscard]] ActorMotion::Point ApplyQuantizedVelocity(ActorMotion::Point pos, i32 vx, i32 vy) const noexcept {
        return m_actor_motion.apply_velocity(pos, vx, vy);
    }
    [[nodiscard]] CellWalk::Fall StepFall(CellWalk::Fall current) const noexcept {
        return m_cell_walk.spin(current.facing, static_cast<i32>(current.height), static_cast<i32>(current.speed),
                                m_cell_walk.gravity);
    }
    [[nodiscard]] bool IsBelowExit(i32 floor_height, i32 actor_height) const noexcept {
        return m_cell_walk.BelowExit(floor_height, actor_height);
    }
    [[nodiscard]] static bool ShouldCancelPersonalAction(const party_modes::PersonalState& state) noexcept {
        if (!state.follower) return state.cancel_input;
        const f64 range =
            state.target_wide ? static_cast<f64>(kDefaultWidePersonalRange) : static_cast<f64>(kDefaultPersonalRange);
        const bool far = std::fabs(state.x - state.target_x) > range || std::fabs(state.y - state.target_y) > range;
        return state.walk_locked || state.leader_busy || state.request_active || far;
    }

    [[nodiscard]] bool RequestLeaderSwitch(const systems::PartyRoster& roster, u32 target_slot) {
        if (m_mode != FieldPartyMode::Walk || roster.ActiveCount() < 2u) return false;
        if (target_slot == 0u || target_slot >= roster.ActiveCount()) return false;
        m_switch = LeaderSwitchState{.step = party_modes::SwitchStep::Gather, .target_slot = target_slot};
        m_mode = FieldPartyMode::LeaderSwitch;
        return true;
    }
    [[nodiscard]] FieldPartyMode TickLeaderSwitch(systems::PartyRoster& roster, FieldCamera& camera,
                                                  const FieldMap* area);

    void BeginLadderClimb(i32 bottom_height, i32 top_height, i32 start_height, i32 grip, Vec2 anchor_pos);
    [[nodiscard]] FieldPartyMode TickLadderClimb(party_ladder::ClimbInput input);

    void SetRegenConfig(FieldRegenConfig config) noexcept {
        config.custom_percent = std::clamp(config.custom_percent, kFieldRegenPercentMin, kFieldRegenPercentMax);
        m_regen_config = config;
    }
    [[nodiscard]] FieldRegenConfig RegenConfig() const noexcept { return m_regen_config; }
    [[nodiscard]] static constexpr i32 EffectiveRegenPercent(FieldRegenConfig config) noexcept {
        switch (config.mode) {
        case FieldRegenMode::Off:
            return 0;
        case FieldRegenMode::Light:
            return kFieldRegenLightPercent;
        case FieldRegenMode::Medium:
            return kFieldRegenMediumPercent;
        case FieldRegenMode::Strong:
            return kFieldRegenStrongPercent;
        case FieldRegenMode::Custom:
            return std::clamp(config.custom_percent, kFieldRegenPercentMin, kFieldRegenPercentMax);
        }
        return 0;
    }
    [[nodiscard]] u32 ApplyStepRegen(entt::registry& reg, const systems::PartyRoster& roster);
    [[nodiscard]] u32 AccumulateDistanceAndRegen(entt::registry& reg, const systems::PartyRoster& roster,
                                                 f32 distance) {
        if (EffectiveRegenPercent(m_regen_config) == 0 || distance <= 0.0f) return 0u;
        m_regen_distance_acc += distance;
        u32 total_updated = 0u;
        while (m_regen_distance_acc >= kDefaultRegenStepTiles) {
            m_regen_distance_acc -= kDefaultRegenStepTiles;
            total_updated += ApplyStepRegen(reg, roster);
        }
        return total_updated;
    }

    [[nodiscard]] FieldPartyMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] const LadderClimbState& LadderState() const noexcept { return m_ladder; }
    [[nodiscard]] const LeaderSwitchState& SwitchState() const noexcept { return m_switch; }
    [[nodiscard]] const std::vector<FieldMemberPose>& Members() const noexcept { return m_members; }
    [[nodiscard]] const std::vector<TrailSample>& Trail() const noexcept { return m_trail; }
    [[nodiscard]] const ActorMotion::ResetState& LeaderMotionState() const noexcept { return m_leader_motion; }

private:
    void PlaceFollowersFromTrail(f32 spacing_tiles) noexcept;
    void TrimTrail(f32 spacing_tiles) noexcept;
    void FinishLadderAt(i32 landing_height) noexcept {
        m_ladder.height = landing_height;
        for (FieldMemberPose& member : m_members) {
            member.climbing = false;
            member.height_units = landing_height;
        }
        if (party_modes::CanFollowerResume(false)) m_mode = FieldPartyMode::Walk;
    }
    void ClearRegenAccumulators() noexcept {
        for (FieldMemberPose& member : m_members) {
            member.hp_regen_acc = 0u;
            member.ap_regen_acc = 0u;
        }
    }

    ActorMotion m_actor_motion{};
    ActorMotion::ResetState m_leader_motion{};
    CellWalk m_cell_walk{};
    FieldPartyMode m_mode = FieldPartyMode::Walk;
    LadderClimbState m_ladder{};
    LeaderSwitchState m_switch{};
    FieldRegenConfig m_regen_config{};
    i32 m_regen_sign = 0;
    f32 m_regen_distance_acc = 0.0f;
    std::vector<FieldMemberPose> m_members;
    std::vector<TrailSample> m_trail;
};

} // namespace bof3
