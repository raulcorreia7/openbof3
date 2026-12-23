#include "field_party_chain.hpp"

#include <bof3/map_geometry.hpp>
#include <bof3/systems/stats.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr f32 kTrailMinSampleDistTiles = 0.125f;
constexpr f32 kTrailHeadroomMultiplier = 2.0f;
constexpr f32 kHalfCellScale = 0.5f;
constexpr usize kDirectOffsetSlots = 2u;
constexpr f32 kHeightToUnitsScale = 16.0f;
constexpr i32 kDefaultJumpVelocity = 32;

void ApplySample(FieldMemberPose& member, const TrailSample& sample) noexcept {
    member.position = sample.position;
    member.height = sample.height;
    member.facing = sample.facing;
    member.height_units = static_cast<i32>(std::lround(sample.height * kHeightToUnitsScale));
}

void PlaceSwitchFollowers(std::vector<FieldMemberPose>& members, const FieldMap* area) noexcept {
    const u32 facing = members[0].facing & party_modes::kFacingMask;
    const Vec2 origin = members[0].position;
    for (usize i = 1u; i < members.size(); ++i) {
        members[i].facing = facing ^ party_modes::kOppositeFacingXor;
        if (i <= kDirectOffsetSlots) {
            const auto off = party_modes::kDefaultSwitchOffsets[facing * kDirectOffsetSlots + (i - 1u)];
            members[i].position = Vec2{origin.x + static_cast<f32>(off.x) * kHalfCellScale,
                                       origin.y + static_cast<f32>(off.y) * kHalfCellScale};
        } else {
            members[i].position = Vec2{origin.x - static_cast<f32>(i) * kDefaultFollowerSpacingTiles, origin.y};
        }
        if (area != nullptr) {
            members[i].height =
                SampleTerrainHeight(area->width, area->height, area->corner_heights, members[i].position);
        }
    }
}

void ApplyTintToFollowers(std::vector<FieldMemberPose>& members, i32 tint_level) noexcept {
    for (usize i = 1u; i < members.size(); ++i) members[i].tint_level = tint_level;
}

void SyncLadderFollowers(std::vector<FieldMemberPose>& members, const LadderClimbState& ladder) noexcept {
    if (members.empty()) return;
    members[0].height_units = ladder.height;
    for (usize i = 1u; i < members.size(); ++i) {
        const party_ladder::FollowerGuide guide{true, members[i - 1u].height_units, members[i].height_units};
        const auto action = party_ladder::FollowerActionStep(ladder.rules, guide);
        if (action == party_ladder::ClimbInput::Up) {
            members[i].height_units = std::min(ladder.top_height, members[i].height_units + ladder.rules.step);
            members[i].climbing = true;
        } else if (action == party_ladder::ClimbInput::Down) {
            members[i].height_units = std::max(ladder.bottom_height, members[i].height_units - ladder.rules.step);
            members[i].climbing = true;
        }
    }
}

[[nodiscard]] std::pair<i64, i64> ResolveMemberMaxPools(const entt::registry& reg, entt::entity member_ent) noexcept {
    if (const auto* resolved = reg.try_get<systems::ResolvedAttributes>(member_ent); resolved != nullptr) {
        return {resolved->max_hp, resolved->max_ap};
    }
    if (const auto* base = reg.try_get<systems::BaseAttributes>(member_ent); base != nullptr) {
        return {base->max_hp, base->max_ap};
    }
    return {0, 0};
}

} // namespace

void FieldPartyChain::Reset() noexcept {
    m_mode = FieldPartyMode::Walk;
    m_ladder = {};
    m_switch = {};
    m_regen_sign = 0;
    m_regen_distance_acc = 0.0f;
    m_members.clear();
    m_trail.clear();
    ResetLeaderMotion();
}

void FieldPartyChain::SyncPartySize(usize active_count, Vec2 leader_pos, f32 leader_height, u32 leader_facing) {
    if (active_count == 0u) {
        m_members.clear();
        m_trail.clear();
        return;
    }
    const usize prev_size = m_members.size();
    m_members.resize(active_count);
    const TrailSample leader{leader_pos, leader_height, leader_facing};
    ApplySample(m_members[0], leader);
    if (prev_size == 0u || m_trail.empty()) {
        m_trail.assign(1u, leader);
    }
    for (usize i = prev_size; i < active_count; ++i) ApplySample(m_members[i], leader);
}

void FieldPartyChain::TrimTrail(f32 spacing_tiles) noexcept {
    if (m_trail.size() <= 1u) return;
    const f32 max_length =
        static_cast<f32>(std::max<usize>(m_members.size(), 1u) + 1u) * spacing_tiles * kTrailHeadroomMultiplier;
    f32 accumulated = 0.0f;
    for (usize i = m_trail.size() - 1u; i > 0u; --i) {
        const Vec2 a = m_trail[i].position;
        const Vec2 b = m_trail[i - 1u].position;
        accumulated += std::hypot(a.x - b.x, a.y - b.y);
        if (accumulated > max_length && i > 1u) {
            m_trail.erase(m_trail.begin(), m_trail.begin() + static_cast<isize>(i - 1u));
            return;
        }
    }
}

void FieldPartyChain::PlaceFollowersFromTrail(f32 spacing_tiles) noexcept {
    if (m_members.size() <= 1u || m_trail.empty()) return;
    usize seg_idx = m_trail.size() - 1u;
    f32 seg_start_dist = 0.0f;
    for (usize member_idx = 1u; member_idx < m_members.size(); ++member_idx) {
        const f32 target_dist = static_cast<f32>(member_idx) * spacing_tiles;
        while (seg_idx > 0u) {
            const TrailSample& newer = m_trail[seg_idx];
            const TrailSample& older = m_trail[seg_idx - 1u];
            const f32 seg_len = std::hypot(newer.position.x - older.position.x, newer.position.y - older.position.y);
            if (seg_start_dist + seg_len >= target_dist && seg_len > 0.0f) {
                const f32 t = std::clamp((target_dist - seg_start_dist) / seg_len, 0.0f, 1.0f);
                ApplySample(m_members[member_idx], TrailSample{Vec2{std::lerp(newer.position.x, older.position.x, t),
                                                                    std::lerp(newer.position.y, older.position.y, t)},
                                                               std::lerp(newer.height, older.height, t), older.facing});
                break;
            }
            seg_start_dist += seg_len;
            --seg_idx;
        }
        if (seg_idx == 0u) ApplySample(m_members[member_idx], m_trail.front());
    }
}

void FieldPartyChain::RecordLeaderMove(Vec2 pos, f32 height, u32 facing, f32 spacing_tiles) {
    if (m_members.empty()) SyncPartySize(1u, pos, height, facing);
    const TrailSample sample{pos, height, facing};
    ApplySample(m_members[0], sample);
    if (m_trail.empty()) {
        m_trail.push_back(sample);
        return;
    }
    const TrailSample& back = m_trail.back();
    if (std::hypot(pos.x - back.position.x, pos.y - back.position.y) >= kTrailMinSampleDistTiles) {
        m_trail.push_back(sample);
        PlaceFollowersFromTrail(spacing_tiles);
        TrimTrail(spacing_tiles);
    }
}

FieldPartyMode FieldPartyChain::TickLeaderSwitch(systems::PartyRoster& roster, FieldCamera& camera,
                                                 const FieldMap* area) {
    if (m_mode != FieldPartyMode::LeaderSwitch) return m_mode;
    if (m_members.empty() || m_switch.target_slot >= roster.ActiveCount()) {
        m_mode = FieldPartyMode::Walk;
        return m_mode;
    }
    switch (m_switch.step) {
    case party_modes::SwitchStep::Gather: {
        const f64 dx = static_cast<f64>(camera.target.x - m_members[0].position.x);
        const f64 dy = static_cast<f64>(camera.target.z - m_members[0].position.y);
        m_switch.camera_steps = party_modes::CameraStepsDefault(dx, dy);
        m_switch.camera_height_delta = party_modes::CameraHeightDeltaDefault(0, m_switch.camera_steps);
        m_switch.spin_timer = 0u;
        m_switch.step = party_modes::SwitchStep::SpinDarken;
        break;
    }
    case party_modes::SwitchStep::SpinDarken:
        ++m_switch.spin_timer;
        m_switch.tint_level = -static_cast<i32>(m_switch.spin_timer << party_modes::kTintFrameShift);
        ApplyTintToFollowers(m_members, m_switch.tint_level);
        if (m_switch.spin_timer >= m_switch.spin_frames) m_switch.step = party_modes::SwitchStep::PlaceMembers;
        break;
    case party_modes::SwitchStep::PlaceMembers:
        std::swap(roster.active_members[0], roster.active_members[m_switch.target_slot]);
        roster.leader = roster.active_members[0];
        if (m_switch.target_slot < m_members.size()) std::swap(m_members[0], m_members[m_switch.target_slot]);
        PlaceSwitchFollowers(m_members, area);
        m_switch.spin_timer = m_switch.spin_frames;
        m_switch.step = party_modes::SwitchStep::SpinRestore;
        break;
    case party_modes::SwitchStep::SpinRestore:
        if (m_switch.spin_timer > 0u) --m_switch.spin_timer;
        m_switch.tint_level = -static_cast<i32>(m_switch.spin_timer << party_modes::kTintFrameShift);
        ApplyTintToFollowers(m_members, m_switch.tint_level);
        if (m_switch.spin_timer == 0u) m_switch.step = party_modes::SwitchStep::End;
        break;
    case party_modes::SwitchStep::End:
        ApplyTintToFollowers(m_members, 0);
        m_mode = FieldPartyMode::Walk;
        break;
    }
    return m_mode;
}

void FieldPartyChain::BeginLadderClimb(i32 bottom_height, i32 top_height, i32 start_height, i32 grip, Vec2 anchor_pos) {
    m_ladder = LadderClimbState{
        .step = party_ladder::ClimbStep::Grab,
        .rules = party_ladder::Rules{},
        .height = start_height,
        .bottom_height = bottom_height,
        .top_height = top_height,
        .grip = grip,
        .anchor_pos = anchor_pos,
    };
    m_mode = FieldPartyMode::LadderClimb;
    if (!m_members.empty()) {
        m_members[0].climbing = true;
        m_members[0].position = anchor_pos;
        m_members[0].height_units = start_height;
    }
}

FieldPartyMode FieldPartyChain::TickLadderClimb(party_ladder::ClimbInput input) {
    if (m_mode == FieldPartyMode::JumpingOff) {
        m_ladder.fall_state = StepFall(m_ladder.fall_state);
        if (m_ladder.fall_state.height <= m_ladder.bottom_height ||
            IsBelowExit(m_ladder.bottom_height, static_cast<i32>(m_ladder.fall_state.height))) {
            FinishLadderAt(m_ladder.bottom_height);
        }
        return m_mode;
    }
    if (m_mode != FieldPartyMode::LadderClimb) return m_mode;
    switch (m_ladder.step) {
    case party_ladder::ClimbStep::Grab:
        m_ladder.step = party_ladder::ClimbStep::Mount;
        break;
    case party_ladder::ClimbStep::Mount:
        m_ladder.step = party_ladder::ClimbStep::Ladder;
        break;
    case party_ladder::ClimbStep::Ladder:
        if (input == party_ladder::ClimbInput::Up) {
            m_ladder.height += m_ladder.rules.step;
            if (m_ladder.height >= m_ladder.top_height - m_ladder.grip) {
                m_ladder.height = m_ladder.top_height;
                m_ladder.step = party_ladder::ClimbStep::Dismount;
            }
        } else if (input == party_ladder::ClimbInput::Down) {
            m_ladder.height -= m_ladder.rules.step;
            if (m_ladder.height <= m_ladder.bottom_height) FinishLadderAt(m_ladder.bottom_height);
        } else if (input == party_ladder::ClimbInput::JumpOff) {
            m_ladder.fall_state = CellWalk::Fall{CellWalk::Facing::South, m_ladder.height, kDefaultJumpVelocity};
            m_mode = FieldPartyMode::JumpingOff;
        }
        break;
    case party_ladder::ClimbStep::Dismount:
        FinishLadderAt(m_ladder.top_height);
        break;
    }
    if (m_mode == FieldPartyMode::LadderClimb) SyncLadderFollowers(m_members, m_ladder);
    return m_mode;
}

u32 FieldPartyChain::ApplyStepRegen(entt::registry& reg, const systems::PartyRoster& roster) {
    const i32 effective_pct = EffectiveRegenPercent(m_regen_config);
    if (effective_pct == 0) return 0u;
    const bool healing = effective_pct > 0;
    if (const i32 sign = healing ? 1 : -1; sign != m_regen_sign) {
        ClearRegenAccumulators();
        m_regen_sign = sign;
    }
    const u64 mag = static_cast<u64>(std::abs(static_cast<i64>(effective_pct)));
    if (m_members.size() < roster.ActiveCount()) m_members.resize(roster.ActiveCount());
    u32 updated = 0u;
    for (usize i = 0u; i < roster.ActiveCount(); ++i) {
        auto* vitals = reg.try_get<systems::Vitals>(roster.active_members[i]);
        if (vitals == nullptr) continue;
        const auto [max_hp, max_ap] = ResolveMemberMaxPools(reg, roster.active_members[i]);
        if (vitals->hp <= 0 || max_hp <= 0) {
            m_members[i].hp_regen_acc = 0u;
            m_members[i].ap_regen_acc = 0u;
            continue;
        }
        const bool hp_changed = StepPoolVital(vitals->hp, max_hp, m_members[i].hp_regen_acc, kFieldRegenBaseHpRate,
                                              kFieldRegenBaseHpFlat, mag, healing, kFieldRegenHpDrainFloor);
        const bool ap_changed = StepPoolVital(vitals->ap, max_ap, m_members[i].ap_regen_acc, kFieldRegenBaseApRate,
                                              kFieldRegenBaseApFlat, mag, healing, kFieldRegenApDrainFloor);
        if (hp_changed || ap_changed) ++updated;
    }
    return updated;
}

} // namespace bof3
