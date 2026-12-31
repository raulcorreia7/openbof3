#include <bof3/sim/field/field_engine.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/forage.hpp>
#include <bof3/systems/field/rock_collision.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

namespace bof3::sim_field {
namespace {

[[nodiscard]] constexpr i32 DivSafe(i32 num, i32 den) noexcept {
    return den != 0 ? num / den : 0;
}

[[nodiscard]] constexpr u8 DirectionToPoint(i32 from_x, i32 from_y, i32 to_x, i32 to_y) noexcept {
    const i32 dx = to_x - from_x;
    const i32 dy = to_y - from_y;
    if (dx < 0 && dy < 0) return static_cast<u8>(Facing::UpLeft);
    if (dx == 0 && dy < 0) return static_cast<u8>(Facing::Up);
    if (dx > 0 && dy < 0) return static_cast<u8>(Facing::UpRight);
    if (dx > 0 && dy == 0) return static_cast<u8>(Facing::Right);
    if (dx > 0 && dy > 0) return static_cast<u8>(Facing::DownRight);
    if (dx == 0 && dy > 0) return static_cast<u8>(Facing::Down);
    if (dx < 0 && dy > 0) return static_cast<u8>(Facing::DownLeft);
    if (dx < 0 && dy == 0) return static_cast<u8>(Facing::Left);
    return static_cast<u8>(Facing::Down);
}

[[nodiscard]] bool CharacterHasWideFootprint(u32 character_id) noexcept {
    return character_id == 2u; // Garr has footprint flag bit 2 (wide) in g_CharFootprintFlags.
}

} // namespace

FieldEngine::FieldEngine(FieldLimits limits, FieldEngineServices services) : m_limits(limits), m_actors(limits) {
    BindServices(services);
}

void FieldEngine::BindServices(FieldEngineServices services) noexcept {
    m_services = services;
    m_sequencer.AttachLuauHost(services.luau);
}

void FieldEngine::SetLimits(FieldLimits limits) noexcept {
    m_limits = limits;
    m_actors.SetLimits(limits);
}

sim_world::WorldFlagStore& FieldEngine::Flags() noexcept {
    return m_services.world != nullptr ? m_services.world->State().flags : m_local_flags;
}

const sim_world::WorldFlagStore& FieldEngine::Flags() const noexcept {
    return m_services.world != nullptr ? m_services.world->State().flags : m_local_flags;
}

void FieldEngine::SyncPartyMembersFromState(i32 spawn_x_fixed, i32 spawn_y_fixed, u8 spawn_facing) {
    const u8 clean_facing = static_cast<u8>(spawn_facing & 7u);
    const i16 ground_z = m_map.Empty() ? 0 : m_map.SampleHeight(spawn_x_fixed, spawn_y_fixed, false);

    m_party_members.clear();
    if (m_services.party != nullptr && !m_services.party->field_order.empty()) {
        usize count = m_services.party->field_order.size();
        if (m_limits.max_active_party > 0u) count = std::min(count, m_limits.max_active_party);
        m_party_members.reserve(count);
        for (usize i = 0u; i < count; ++i) {
            const u32 cid = m_services.party->field_order[i];
            FieldPartyMember m{};
            m.slot = static_cast<u32>(i);
            m.character_id = cid;
            m.x_fixed = spawn_x_fixed;
            m.y_fixed = spawn_y_fixed;
            m.SetPosZInt(ground_z);
            m.facing = clean_facing;
            m.wide_footprint = CharacterHasWideFootprint(cid);
            m.hidden = (i > 0u && (spawn_facing & 0x80u) == 0u);
            m_party_members.push_back(m);
        }
    } else {
        FieldPartyMember leader{};
        leader.slot = 0u;
        leader.character_id = 0u;
        leader.x_fixed = spawn_x_fixed;
        leader.y_fixed = spawn_y_fixed;
        leader.SetPosZInt(ground_z);
        leader.facing = clean_facing;
        m_party_members.push_back(leader);
    }
}

AreaSetupResult FieldEngine::LoadArea(u16 area_id, FieldMapGrid map, i32 spawn_x_fixed, i32 spawn_y_fixed,
                                      u8 spawn_facing, Span<const u8> setup_stream) {
    m_area_id = area_id;
    m_map = std::move(map);
    m_actors.Clear();

    (void)m_sequencer.ApplyPendingChapterAdvance(Flags(), m_services.phases);

    SyncPartyMembersFromState(spawn_x_fixed, spawn_y_fixed, spawn_facing);

    const i16 ground_z = m_map.Empty() ? 0 : m_map.SampleHeight(spawn_x_fixed, spawn_y_fixed, false);
    m_camera.Reset(spawn_x_fixed, spawn_y_fixed, ground_z);

    if ((spawn_facing & 0x80u) == 0u && m_party_members.size() >= 2u) {
        m_gather.begin(PartyGather::Mode::Follow,
                       PartyGather::Point{static_cast<f64>(spawn_x_fixed) / static_cast<f64>(kCoordOne),
                                          static_cast<f64>(spawn_y_fixed) / static_cast<f64>(kCoordOne)});
    } else {
        m_gather.Stop();
    }

    if (m_services.world != nullptr) {
        (void)m_services.world->EnterArea(area_id, spawn_x_fixed >> kCoordShift, spawn_y_fixed >> kCoordShift,
                                          static_cast<u8>(spawn_facing & 7u), m_services.catalog, m_services.phases);
    }

    AreaSetupResult setup_res{};
    if (!setup_stream.empty()) {
        ScriptRuntimeContext ctx = MakeScriptContext();
        setup_res = AreaSetupVm::ExecuteStream(setup_stream, ctx);
    }
    return setup_res;
}

WalkVelocityPlan FieldEngine::ComputeWalkVelocity(const FieldPartyMember& member, u8 facing, u8 speed_index,
                                                  bool double_duration) const noexcept {
    WalkVelocityPlan plan{};
    const u8 dir = facing & 7u;
    u8 idx = speed_index;

    if (m_services.luau != nullptr) {
        const auto [val, cancelled] =
            m_services.luau->InvokeGameHook("field.walk_speed", static_cast<f64>(idx), "walk");
        if (!cancelled && std::isfinite(val)) {
            idx = static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(val)), 1, 5));
        }
    }

    auto compute_for = [&](u8 cur_idx) noexcept {
        const u8 rate = cur_idx < kRouteSpeedScaleCount ? kRouteSpeedScale[cur_idx] : 0u;
        const u32 base_ticks =
            (dir == static_cast<u8>(Facing::UpRight) || dir == static_cast<u8>(Facing::DownLeft)) ? 32u : 16u;
        u32 ticks = static_cast<u32>(DivSafe(static_cast<i32>(base_ticks), static_cast<i32>(rate)));
        if (double_duration) ticks *= 2u;

        plan.final_speed_index = cur_idx;
        plan.timer = static_cast<u8>(std::min<u32>(ticks, 255u));
        plan.vel_x = kFacingOffsets[dir].x * static_cast<i32>(rate);
        plan.vel_y = kFacingOffsets[dir].y * static_cast<i32>(rate);
        plan.dest_x_fixed = member.x_fixed + plan.vel_x * static_cast<i32>(plan.timer);
        plan.dest_y_fixed = member.y_fixed + plan.vel_y * static_cast<i32>(plan.timer);

        bool is_step = false;
        i16 target_z = m_map.Empty() ? member.PosZInt()
                                     : m_map.SampleHeightStep(plan.dest_x_fixed, plan.dest_y_fixed, dir,
                                                              member.height_offset_enabled, is_step);
        if (is_step && !m_map.Empty()) {
            target_z = m_map.SampleHeight(plan.dest_x_fixed, plan.dest_y_fixed, member.height_offset_enabled);
        }
        plan.dest_z = target_z;
        plan.vel_z =
            DivSafe(static_cast<i32>(target_z) - static_cast<i32>(member.PosZInt()), static_cast<i32>(plan.timer));
        return is_step;
    };

    const bool is_step = compute_for(idx);
    // Exact Area_CheckWalkStepHeight parity: steep climb (>= 0x80) without step seam drops speed index by 1.
    if (!is_step && idx > 1u &&
        (static_cast<i32>(plan.dest_z) - static_cast<i32>(member.PosZInt())) >= kSteepSlopeThreshold) {
        plan.slowed_by_slope = true;
        (void)compute_for(static_cast<u8>(idx - 1u));
    }
    return plan;
}

bool FieldEngine::StepFollowerFollow(usize follower_index) {
    if (follower_index == 0u || follower_index >= m_party_members.size()) return false;
    FieldPartyMember& follower = m_party_members[follower_index];
    const FieldPartyMember& target_member = m_party_members[follower_index - 1u];

    const i32 tgt_x = target_member.x_fixed + target_member.vel_x * static_cast<i32>(target_member.timer);
    const i32 tgt_y = target_member.y_fixed + target_member.vel_y * static_cast<i32>(target_member.timer);
    const i32 span = target_member.wide_footprint ? (kCoordOne * 2) : (kCoordOne + static_cast<i32>(kCoordHalf));
    const i32 near_x = tgt_x - kFacingStepOffsets[target_member.facing & 7u].x * 2;
    const i32 near_y = tgt_y - kFacingStepOffsets[target_member.facing & 7u].y * 2;

    if (std::abs(follower.x_fixed - tgt_x) <= span && std::abs(follower.y_fixed - tgt_y) <= span) {
        follower.vel_x = 0;
        follower.vel_y = 0;
        follower.vel_z = 0;
        follower.motion_mode = MemberMotionMode::Idle;
        return false;
    }

    const i32 dx = std::abs(follower.x_fixed - near_x);
    const i32 dy = std::abs(follower.y_fixed - near_y);
    u8 desired_speed = target_member.speed_index;
    if (dx > (kCoordOne * 6) || dy > (kCoordOne * 6)) {
        desired_speed = kWalkSpeedCatchup;
    } else if (dx > (kCoordOne * 2) || dy > (kCoordOne * 2)) {
        desired_speed = static_cast<u8>(target_member.speed_index + 1u);
    }
    follower.speed_index = std::clamp<u8>(desired_speed, kWalkSpeedNormal, kWalkSpeedCatchup);

    const u8 saved_dir = follower.facing;
    follower.facing = DirectionToPoint(follower.x_fixed, follower.y_fixed, near_x, near_y);
    const WalkVelocityPlan plan = ComputeWalkVelocity(follower, follower.facing, follower.speed_index, false);

    const i32 prev_dist = std::abs(follower.x_fixed - near_x) + std::abs(follower.y_fixed - near_y);
    const i32 next_dist = std::abs(plan.dest_x_fixed - near_x) + std::abs(plan.dest_y_fixed - near_y);
    const bool blocked =
        !m_map.Empty() && m_map.TestPlacementBlocked(plan.dest_x_fixed, plan.dest_y_fixed, follower.wide_footprint,
                                                     follower.PosZInt(), follower.height_offset_enabled);
    if (blocked || prev_dist < next_dist) {
        if (follower.offscreen && !m_map.Empty()) {
            const i32 snap_x = tgt_x & ~0x7FFF;
            const i32 snap_y = tgt_y & ~0x7FFF;
            const i16 snap_z = m_map.SampleHeight(snap_x, snap_y, follower.height_offset_enabled);
            if (!m_map.TestPlacementBlocked(snap_x, snap_y, follower.wide_footprint, snap_z,
                                            follower.height_offset_enabled)) {
                follower.x_fixed = snap_x;
                follower.y_fixed = snap_y;
                follower.SetPosZInt(snap_z);
                follower.hidden = false;
                follower.offscreen = false;
                return true;
            }
        }
        follower.facing = saved_dir;
        follower.motion_mode = MemberMotionMode::Idle;
        return false;
    }

    follower.x_fixed = plan.dest_x_fixed;
    follower.y_fixed = plan.dest_y_fixed;
    follower.SetPosZInt(plan.dest_z);
    follower.hidden = false;
    follower.motion_mode = MemberMotionMode::Walking;
    return true;
}

PartyGather::Plan FieldEngine::StepGather(PartyGather::Mode mode_override) {
    if (!m_gather.active && !m_party_members.empty()) {
        m_gather.begin(mode_override,
                       PartyGather::Point{static_cast<f64>(m_party_members[0u].x_fixed) / static_cast<f64>(kCoordOne),
                                          static_cast<f64>(m_party_members[0u].y_fixed) / static_cast<f64>(kCoordOne)});
    }
    if (m_party_members.empty()) return {};

    const PartyGather::State s{
        .count = static_cast<u32>(m_party_members.size()),
        .leader = {static_cast<f64>(m_party_members[0u].x_fixed) / static_cast<f64>(kCoordOne),
                   static_cast<f64>(m_party_members[0u].y_fixed) / static_cast<f64>(kCoordOne)},
        .forward = true,
        .skipped = false,
        .previous_skipped = false,
        .previous_ready = true,
        .leader_ready = m_party_members[0u].motion_mode != MemberMotionMode::Jumping,
    };
    const PartyGather::Plan plan = m_gather.Advance(s);
    if (plan.action == PartyGather::Action::Leader) {
        m_party_members[0u].hidden = false;
        m_gather.slot = plan.next;
    } else if (plan.action == PartyGather::Action::Followers) {
        for (usize i = 1u; i < m_party_members.size(); ++i) {
            m_party_members[i].hidden = false;
            m_party_members[i].motion_mode = MemberMotionMode::Gathering;
        }
        m_gather.slot = plan.next;
    } else if (plan.action == PartyGather::Action::Drop) {
        if (m_gather.slot < m_party_members.size()) {
            auto& m = m_party_members[m_gather.slot];
            m.hidden = false;
            const i16 ground = m_map.Empty() ? 0 : m_map.SampleHeight(m.x_fixed, m.y_fixed, m.height_offset_enabled);
            m.SetPosZInt(static_cast<i16>(ground + 0x7D0));
            m.vel_x = 0;
            m.vel_y = 0;
            m.vel_z = 0;
            m.gravity = -8;
            m.motion_mode = MemberMotionMode::Jumping;
            m.jump_step = JumpSubStep::Fall;
        }
        m_gather.slot = plan.next;
    } else if (plan.action == PartyGather::Action::Walk || plan.action == PartyGather::Action::LadderForward ||
               plan.action == PartyGather::Action::LadderBack) {
        if (m_gather.slot < m_party_members.size()) {
            m_party_members[m_gather.slot].hidden = false;
        }
        m_gather.slot = plan.next;
    }

    if (plan.complete) m_gather.Stop();
    return plan;
}

bool FieldEngine::StepJump(usize member_index, FieldEventBatch& out_events) {
    if (member_index >= m_party_members.size()) return false;
    FieldPartyMember& m = m_party_members[member_index];
    const i32 size_scale = m.wide_footprint ? 2 : 1;

    switch (m.jump_step) {
    case JumpSubStep::Start:
        m.motion_mode = MemberMotionMode::Jumping;
        m.speed_index = kWalkSpeedNormal;
        m.hard_landing = false;
        m.jump_step = JumpSubStep::Launch;
        return true;

    case JumpSubStep::Launch: {
        const u8 rate = m.speed_index < kRouteSpeedScaleCount ? kRouteSpeedScale[m.speed_index] : 4u;
        const u8 dir = m.facing & 7u;
        m.timer = static_cast<u8>(DivSafe(32, rate));
        m.vel_x = kFacingOffsets[dir].x * static_cast<i32>(rate) * size_scale;
        m.vel_y = kFacingOffsets[dir].y * static_cast<i32>(rate) * size_scale;
        m.vel_z = size_scale << 6;
        m.gravity = -(size_scale * 8);
        if (member_index == 0u) {
            m_camera.State().scroll_x_fixed = m.x_fixed + m.vel_x * static_cast<i32>(m.timer);
            m_camera.State().scroll_y_fixed = m.y_fixed + m.vel_y * static_cast<i32>(m.timer);
            m_camera.State().speed = static_cast<i16>(rate * 8);
        }
        out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 4u});
        if (m.timer > 0u) --m.timer;
        m.vel_z += m.gravity;
        m.x_fixed += m.vel_x;
        m.y_fixed += m.vel_y;
        m.SetPosZInt(static_cast<i16>(m.PosZInt() + m.vel_z));
        m.jump_step = JumpSubStep::Travel;
        return true;
    }

    case JumpSubStep::Travel:
        if (m.timer == 0u) {
            m.vel_x = 0;
            m.vel_y = 0;
            m.jump_step = JumpSubStep::Fall;
        } else {
            --m.timer;
        }
        m.vel_z += m.gravity;
        m.x_fixed += m.vel_x;
        m.y_fixed += m.vel_y;
        m.SetPosZInt(static_cast<i16>(m.PosZInt() + m.vel_z));
        if (member_index == 0u) m_camera.AdvanceScrollHeight(m.PosZInt(), m_map.ScrollSeat() != 0u);
        return true;

    case JumpSubStep::Fall: {
        m.vel_z += m.gravity;
        m.x_fixed += m.vel_x;
        m.y_fixed += m.vel_y;
        m.SetPosZInt(static_cast<i16>(m.PosZInt() + m.vel_z));
        const i16 floor_z = m_map.Empty() ? 0 : m_map.SampleHeight(m.x_fixed, m.y_fixed, m.height_offset_enabled);
        if (m.PosZInt() < floor_z) {
            m.SetPosZInt(floor_z);
            m.hard_landing = (m.vel_z < kHardLandingThreshold);
            m.vel_z = 0;
            m.gravity = 0;
            m.jump_step = JumpSubStep::Land;
        }
        if (member_index == 0u) m_camera.AdvanceScrollHeight(m.PosZInt(), m_map.ScrollSeat() != 0u);
        return true;
    }

    case JumpSubStep::Land:
        m.vel_x = 0;
        m.vel_y = 0;
        m.vel_z = 0;
        m.gravity = 0;
        m.motion_mode = MemberMotionMode::Idle;
        m.jump_step = JumpSubStep::Start;
        return false;
    }
    return false;
}

bool FieldEngine::StepLadderClimb(usize member_index, ClimbOp op, FieldEventBatch& out_events) {
    if (member_index >= m_party_members.size()) return false;
    FieldPartyMember& m = m_party_members[member_index];
    const usize cid = m.character_id < kCharSlotTableCount ? static_cast<usize>(m.character_id) : 0u;
    const i16 hold_offset = kClimbHeightOffsets[cid];
    const i32 reach = (m.wide_footprint ? 1 : 0) + 2;
    const i32 ahead_x = m.x_fixed + kFacingStepOffsets[m.facing & 7u].x * reach;
    const i32 ahead_y = m.y_fixed + kFacingStepOffsets[m.facing & 7u].y * reach;

    switch (op) {
    case ClimbOp::Mount:
        m.motion_mode = MemberMotionMode::Climbing;
        m.vel_x = 0;
        m.vel_y = 0;
        m.vel_z = 0;
        return true;

    case ClimbOp::ClimbUp: {
        m.motion_mode = MemberMotionMode::Climbing;
        m.SetPosZInt(static_cast<i16>(m.PosZInt() + 16));
        const i16 ground_ahead = m_map.Empty() ? 0 : m_map.SampleHeight(ahead_x, ahead_y, m.height_offset_enabled);
        if (m.PosZInt() >= static_cast<i16>(ground_ahead - hold_offset)) {
            m.motion_mode = MemberMotionMode::Idle;
        }
        if (member_index == 0u) m_camera.AdvanceScrollHeight(m.PosZInt(), m_map.ScrollSeat() != 0u);
        return true;
    }

    case ClimbOp::ClimbDown: {
        m.motion_mode = MemberMotionMode::Climbing;
        m.SetPosZInt(static_cast<i16>(m.PosZInt() - 16));
        const i16 ground = m_map.Empty() ? 0 : m_map.SampleHeight(m.x_fixed, m.y_fixed, m.height_offset_enabled);
        if (m.PosZInt() < ground) {
            m.SetPosZInt(ground);
            m.motion_mode = MemberMotionMode::Idle;
        }
        if (member_index == 0u) m_camera.AdvanceScrollHeight(m.PosZInt(), m_map.ScrollSeat() != 0u);
        return true;
    }

    case ClimbOp::JumpOff:
        m.facing = static_cast<u8>((m.facing ^ 4u) & 7u);
        m.vel_x = 0;
        m.vel_y = 0;
        m.vel_z = 0;
        m.gravity = -8;
        m.motion_mode = MemberMotionMode::Jumping;
        m.jump_step = JumpSubStep::Fall;
        out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 4u});
        return true;

    case ClimbOp::Dismount: {
        const i16 ground_ahead = m_map.Empty() ? 0 : m_map.SampleHeight(ahead_x, ahead_y, m.height_offset_enabled);
        m.x_fixed = ahead_x;
        m.y_fixed = ahead_y;
        m.SetPosZInt(ground_ahead);
        m.motion_mode = MemberMotionMode::Idle;
        return true;
    }
    }
    return false;
}

void FieldEngine::EvaluateFloorAndStatusStep(usize member_index, FieldEventBatch& out_events) {
    if (member_index >= m_party_members.size() || m_services.party == nullptr) return;
    FieldPartyMember& m = m_party_members[member_index];
    auto* chr = m_services.party->FindCharacterById(m.character_id);
    if (chr == nullptr) return;

    // 1. Floor hazard check (0x80..0x88) matching Party_FloorDamageUpdate.
    if (!m_map.Empty() && (m_game_flags & 0x400u) == 0u) {
        for (usize i = 0u; i < kFloorDamageTypeCount; ++i) {
            const u8 code = static_cast<u8>(0x80u + i);
            if (m_map.TestMapCells(m.x_fixed, m.y_fixed, m.wide_footprint, code, false)) {
                const FloorDamageRow& row = kFloorDamages[i];
                if (row.hp_loss > 0u) {
                    chr->hp = std::max<i64>(1, chr->hp - static_cast<i64>(row.hp_loss));
                }
                if (row.ap_loss > 0u) {
                    chr->ap = std::max<i64>(0, chr->ap - static_cast<i64>(row.ap_loss));
                }
                if ((row.status_bits & sim_rules::kStatusPoisoned) != 0u) {
                    chr->status |= sim_rules::kStatusPoisoned;
                    m.poison_counter = 0x0Au;
                }
                if ((row.status_bits & sim_rules::kStatusConfused) != 0u) {
                    chr->status |= sim_rules::kStatusConfused;
                    m.confusion_countdown = 0x28u;
                }
                out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 8u});
                break;
            }
        }
    }

    // 2. Poison tick matching Party_TickPoison (every 10 steps loses 1 HP, floors at 1).
    if ((chr->status & sim_rules::kStatusPoisoned) != 0u) {
        if (m.poison_counter == 0u) m.poison_counter = 0x0Au;
        if (--m.poison_counter == 0u) {
            m.poison_counter = 0x0Au;
            chr->hp = std::max<i64>(1, chr->hp - 1);
            out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 8u});
        }
    }

    // 3. Confusion countdown matching Party_TickConfusion.
    if ((chr->status & sim_rules::kStatusConfused) != 0u && m.confusion_countdown > 0u) {
        if (--m.confusion_countdown == 0u) {
            chr->status &= static_cast<u16>(~sim_rules::kStatusConfused);
        }
    }

    // 4. Equipment HP regen matching Party_RegenHPByEquipment (Cupid's Lyre=22, Ivory Charm=24, Life Armor=60).
    constexpr u32 kAccessoryIvoryCharmId = 24u;
    constexpr u32 kArmorLifeArmorId = 60u;
    i64 regen = 0;
    if (sim_party::CountEquippedItem(*chr, sim_party::ItemCategory::Accessory, sim_party::kAccessoryCupidsLyreId) > 0) {
        ++regen;
    }
    if (sim_party::CountEquippedItem(*chr, sim_party::ItemCategory::Accessory, kAccessoryIvoryCharmId) > 0) {
        ++regen;
    }
    if (sim_party::CountEquippedItem(*chr, sim_party::ItemCategory::Armor, kArmorLifeArmorId) > 0) {
        ++regen;
    }
    if (regen > 0) {
        chr->hp = std::min(chr->derived_stats.max_hp, chr->hp + regen);
    }
}

bool FieldEngine::ExecutePersonalAction(CharacterForm form, u32 roll_value, FieldEventBatch& out_events,
                                        i64& out_zenny_delta, u32& out_item_id) {
    FieldPartyMember* leader = Leader();
    if (leader == nullptr) return false;

    const PersonalActionProfile profile = PersonalActionRules::ActionProfile(form);
    const u8 dir = PersonalActionRules::SnapOddBack(leader->facing);
    const i32 target_x = leader->CellX() + kFacingCellSteps[dir & 7u].x;
    const i32 target_y = leader->CellY() + kFacingCellSteps[dir & 7u].y;
    const u8 cell_code = m_map.GetCellCode(target_x, target_y);

    switch (profile.kind) {
    case PersonalActionKind::WalkInteract: { // Ryu sword slash / forage sweep
        const FieldForage forage{};
        const u32 bonus_coins = forage.coins(roll_value & 0x0Fu);
        if (bonus_coins > 0u) {
            out_zenny_delta = static_cast<i64>(bonus_coins);
            if (m_services.party != nullptr) {
                sim_party::PartyActionContext ctx{
                    .state = m_services.party,
                    .catalog = m_services.catalog,
                    .rules = m_services.rules,
                };
                (void)sim_party::GameAction(ctx, sim_party::AddZennyPayload{.amount = out_zenny_delta}).Execute();
            }
            out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 6u});
            return true;
        }
        return TryCollectPickup(target_x, target_y, out_events, out_zenny_delta, out_item_id);
    }

    case PersonalActionKind::GarrFieldTask: { // Garr pushes 0x11 push-block one cell forward if clear
        if (cell_code != BlockMotion::kBlockCode) return false;
        const i32 push_x = target_x + kFacingCellSteps[dir & 7u].x;
        const i32 push_y = target_y + kFacingCellSteps[dir & 7u].y;
        if (!m_map.InBounds(push_x, push_y) || m_map.IsCellBlocked(push_x, push_y)) return false;
        m_map.SetCellCode(target_x, target_y, static_cast<u8>(CellType::Open));
        m_map.SetCellCode(push_x, push_y, static_cast<u8>(BlockMotion::kBlockCode));
        out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 12u});
        return true;
    }

    case PersonalActionKind::PersonalKick: { // Teepo / Peco kick debris or berry trees
        const auto kind = PersonalActionRules::ClassifyKickCell(cell_code);
        if (kind == PersonalActionRules::KickCellKind::Debris) {
            if (PersonalActionRules::KickDebrisBonus(roll_value & 0x0Fu)) {
                out_zenny_delta = 10;
                if (m_services.party != nullptr) {
                    sim_party::PartyActionContext ctx{
                        .state = m_services.party,
                        .catalog = m_services.catalog,
                        .rules = m_services.rules,
                    };
                    (void)sim_party::GameAction(ctx, sim_party::AddZennyPayload{.amount = out_zenny_delta}).Execute();
                }
            }
            out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 9u});
            return true;
        }
        if (kind == PersonalActionRules::KickCellKind::BerryTree) {
            const auto outcome = PersonalActionRules::KickBerryOutcome(roll_value & 0x0Fu);
            if (outcome == PersonalActionRules::BerryOutcome::Berries) {
                out_item_id = 1u;
                if (m_services.party != nullptr) {
                    sim_party::PartyActionContext ctx{
                        .state = m_services.party,
                        .catalog = m_services.catalog,
                        .rules = m_services.rules,
                    };
                    (void)sim_party::GameAction(ctx,
                                                sim_party::AddItemPayload{.category = sim_party::ItemCategory::Item,
                                                                          .item_id = out_item_id,
                                                                          .count = 1})
                        .Execute();
                }
            } else if (outcome == PersonalActionRules::BerryOutcome::Caterpillar) {
                out_events.battles.push_back(BattleTrigger{.encounter_id = 1u, .is_scripted = true});
            }
            out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 9u});
            return true;
        }
        // Peco rock-kick test via RockCollision when facing an unobstructed path.
        if (form == CharacterForm::Peco &&
            !m_map.TestRockCellBlocked(target_x, target_y, static_cast<i32>(leader->PosZInt()))) {
            out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 10u});
            return true;
        }
        return false;
    }

    case PersonalActionKind::LinkSlot: { // Momo cannon projectile check along facing ray
        for (i32 dist = 1; dist <= 6; ++dist) {
            const i32 px = leader->x_fixed + kFacingStepOffsets[dir & 7u].x * (dist * 2);
            const i32 py = leader->y_fixed + kFacingStepOffsets[dir & 7u].y * (dist * 2);
            if (const auto hit_actor = m_actors.FindActorSlotInRange(px, py, leader->PosZInt(), 0)) {
                out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 14u});
                out_events.dialogues.push_back(DialogueTrigger{.actor_slot = *hit_actor, .facing = dir});
                return true;
            }
            if (m_map.GetCellCode(px >> kCoordShift, py >> kCoordShift) == BlockMotion::kBlockCode) {
                m_map.SetCellCode(px >> kCoordShift, py >> kCoordShift, static_cast<u8>(CellType::Open));
                out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 14u});
                return true;
            }
        }
        return false;
    }

    case PersonalActionKind::SpawnedActorTurn: // Nina
        out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 7u});
        return true;

    case PersonalActionKind::Clear:
    default:
        return false;
    }
}

bool FieldEngine::TryCollectPickup(i32 cell_x, i32 cell_y, FieldEventBatch& out_events, i64& out_zenny_delta,
                                   u32& out_item_id) {
    SearchPickupSpec* pickup = m_map.FindPickupAt(cell_x, cell_y);
    if (pickup == nullptr) return false;

    auto& flags = Flags();
    const bool already_flagged =
        pickup->flag_bit != 0xFFu &&
        (pickup->is_chest ? flags.TestChestFlag(pickup->flag_bit) : flags.TestSearchSpotFlag(pickup->flag_bit));
    if (pickup->collected || already_flagged) {
        out_events.dialogues.push_back(DialogueTrigger{.message_id = 0xFFFFu, .dialogue_key = "system.nothing_found"});
        return false;
    }

    if (pickup->is_zenny) {
        out_zenny_delta = static_cast<i64>(pickup->zenny_amount);
        if (m_services.party != nullptr) {
            sim_party::PartyActionContext ctx{
                .state = m_services.party,
                .catalog = m_services.catalog,
                .rules = m_services.rules,
            };
            (void)sim_party::GameAction(ctx, sim_party::AddZennyPayload{.amount = out_zenny_delta}).Execute();
            if (pickup->is_chest) {
                ++m_services.party->chests_opened;
            } else {
                ++m_services.party->search_spots_found;
            }
        }
    } else {
        out_item_id = pickup->item_id;
        if (m_services.party != nullptr) {
            sim_party::PartyActionContext ctx{
                .state = m_services.party,
                .catalog = m_services.catalog,
                .rules = m_services.rules,
            };
            const auto add_res =
                sim_party::GameAction(ctx,
                                      sim_party::AddItemPayload{
                                          .category = static_cast<sim_party::ItemCategory>(pickup->category),
                                          .item_id = pickup->item_id,
                                          .count = 1,
                                      })
                    .Execute();
            if (!add_res.executed) {
                out_events.dialogues.push_back(
                    DialogueTrigger{.message_id = 0xFFFEu, .dialogue_key = "system.search_no_room"});
                return false;
            }
            if (pickup->is_chest) {
                ++m_services.party->chests_opened;
            } else {
                ++m_services.party->search_spots_found;
            }
        }
    }

    pickup->collected = true;
    if (pickup->flag_bit != 0xFFu) {
        if (pickup->is_chest) {
            flags.SetChestFlag(pickup->flag_bit);
        } else {
            flags.SetSearchSpotFlag(pickup->flag_bit);
        }
    }
    if (!pickup->vanishes_on_take) {
        m_map.SetCellCode(cell_x, cell_y, static_cast<u8>(CellType::Solid));
    }
    out_events.audio_cues.push_back(AudioCue{.kind = AudioCueKind::PlaySe, .cue_id = 6u});
    out_events.dialogues.push_back(DialogueTrigger{.message_id = 0x0001u, .dialogue_key = "system.search_found"});
    return true;
}

Opt<TransitionRequest> FieldEngine::TryResolvePortal(i32 cell_x, i32 cell_y) {
    const auto resolved = m_map.ResolvePortalAtCell(cell_x, cell_y, Flags());
    if (!resolved.has_value()) return std::nullopt;

    TransitionRequest req{
        .target_area_id = resolved->target_area_id,
        .dest_x_fixed = resolved->dest_x_fixed,
        .dest_y_fixed = resolved->dest_y_fixed,
        .dest_facing = resolved->dest_facing,
        .entry_style = resolved->entry_style,
        .is_world_map = resolved->is_world_map,
        .advance_chapter = m_sequencer.State().ChapterAdvancePending(),
    };

    if (m_services.luau != nullptr) {
        const Str tag = std::format("portal_{}_{}_{}", m_area_id, cell_x, cell_y);
        const auto [val, cancelled] =
            m_services.luau->InvokeGameHook("field.portal_override", static_cast<f64>(req.target_area_id), tag);
        if (cancelled) return std::nullopt;
        if (std::isfinite(val)) {
            const i64 override_area = static_cast<i64>(std::llround(val));
            if (override_area >= 0 && override_area <= 0xFFFF) {
                req.target_area_id = static_cast<u16>(override_area);
                req.is_world_map = sim_world::FindWorldMapRegion(req.target_area_id) < sim_world::kWorldMapRegionCount;
            }
        }
    }
    return req;
}

ScriptRuntimeContext FieldEngine::MakeScriptContext(FieldEventBatch* events) noexcept {
    const FieldPartyMember* leader = Leader();
    return ScriptRuntimeContext{
        .map = &m_map,
        .actors = &m_actors,
        .camera = &m_camera,
        .flags = &Flags(),
        .party = m_services.party,
        .area_id = m_area_id,
        .cell_type = 0u,
        .scenario_id = m_sequencer.State().scenario_id,
        .scenario_step = static_cast<u8>(m_sequencer.State().step),
        .scenario_flags = m_sequencer.State().flags,
        .script_scenario_id = m_sequencer.State().scenario_id,
        .leader_character_id = leader != nullptr ? static_cast<u8>(leader->character_id) : u8{0u},
        .leader_facing = leader != nullptr ? leader->facing : u8{0u},
        .leader_x_fixed = leader != nullptr ? leader->x_fixed : 0,
        .leader_y_fixed = leader != nullptr ? leader->y_fixed : 0,
        .game_flags = m_game_flags,
        .events = events,
    };
}

ActionValidation FieldAction::Query() const {
    if (m_engine == nullptr) {
        return {.allowed = false, .reason = FieldRejectReason::MissingEngine, .detail = "missing field engine"};
    }

    return std::visit(
        [this](const auto& p) -> ActionValidation {
            using T = std::decay_t<decltype(p)>;
            if constexpr (std::is_same_v<T, WalkFieldPayload>) {
                const FieldPartyMember* leader = m_engine->Leader();
                if (leader == nullptr) return {.allowed = false, .reason = FieldRejectReason::NoPartyLeader};
                if ((m_engine->GameFlags() & kGameFlagScriptActive) != 0u) {
                    return {.allowed = false, .reason = FieldRejectReason::ScriptLocked};
                }
                const u8 speed = p.dash ? kWalkSpeedDash : kWalkSpeedNormal;
                const WalkVelocityPlan plan = m_engine->ComputeWalkVelocity(*leader, p.facing, speed, false);
                if (!m_engine->Map().Empty()) {
                    if (m_engine->Map().IsStepTooHigh(plan.dest_x_fixed, plan.dest_y_fixed, p.facing,
                                                      leader->height_offset_enabled)) {
                        return {.allowed = false,
                                .reason = FieldRejectReason::BlockedByHeight,
                                .projected_x_fixed = plan.dest_x_fixed,
                                .projected_y_fixed = plan.dest_y_fixed,
                                .projected_z = plan.dest_z};
                    }
                    const bool actor_hit = m_engine->Actors()
                                               .FindActorSlotInRange(plan.dest_x_fixed, plan.dest_y_fixed,
                                                                     leader->PosZInt(), leader->wide_footprint ? 1 : 0)
                                               .has_value();
                    if (actor_hit) {
                        return {.allowed = false, .reason = FieldRejectReason::BlockedByActor};
                    }
                    if (m_engine->Map().TestPlacementBlocked(plan.dest_x_fixed, plan.dest_y_fixed,
                                                             leader->wide_footprint, leader->PosZInt(),
                                                             leader->height_offset_enabled)) {
                        return {.allowed = false, .reason = FieldRejectReason::BlockedByTerrain};
                    }
                }
                return {.allowed = true,
                        .projected_x_fixed = plan.dest_x_fixed,
                        .projected_y_fixed = plan.dest_y_fixed,
                        .projected_z = plan.dest_z,
                        .projected_area_id = m_engine->CurrentAreaId()};
            } else if constexpr (std::is_same_v<T, JumpFieldPayload>) {
                const FieldPartyMember* leader = m_engine->Leader();
                if (leader == nullptr) return {.allowed = false, .reason = FieldRejectReason::NoPartyLeader};
                return {.allowed = true, .projected_area_id = m_engine->CurrentAreaId()};
            } else if constexpr (std::is_same_v<T, ClimbFieldPayload>) {
                const FieldPartyMember* leader = m_engine->Leader();
                if (leader == nullptr) return {.allowed = false, .reason = FieldRejectReason::NoPartyLeader};
                return {.allowed = true, .projected_area_id = m_engine->CurrentAreaId()};
            } else if constexpr (std::is_same_v<T, PersonalFieldPayload>) {
                if (m_engine->Leader() == nullptr)
                    return {.allowed = false, .reason = FieldRejectReason::NoPartyLeader};
                return {.allowed = true, .projected_area_id = m_engine->CurrentAreaId()};
            } else if constexpr (std::is_same_v<T, InteractFieldPayload>) {
                const FieldPartyMember* leader = m_engine->Leader();
                if (leader == nullptr) return {.allowed = false, .reason = FieldRejectReason::NoPartyLeader};
                const i32 fx = leader->CellX() + kFacingCellSteps[leader->facing & 7u].x;
                const i32 fy = leader->CellY() + kFacingCellSteps[leader->facing & 7u].y;
                const bool has_pickup = m_engine->Map().FindPickupAt(fx, fy) != nullptr;
                const bool has_actor =
                    m_engine->Actors()
                        .FindActorSlotInRange(fx << kCoordShift, fy << kCoordShift, leader->PosZInt(), 0)
                        .has_value();
                if (!has_pickup && !has_actor) {
                    return {.allowed = false, .reason = FieldRejectReason::NoPickupOrTarget};
                }
                return {
                    .allowed = true, .projected_x_fixed = fx << kCoordShift, .projected_y_fixed = fy << kCoordShift};
            } else if constexpr (std::is_same_v<T, SwitchLeaderFieldPayload>) {
                if (p.target_slot == 0u || p.target_slot >= m_engine->PartyMembers().size()) {
                    return {.allowed = false, .reason = FieldRejectReason::InvalidPartySlot};
                }
                return {.allowed = true, .projected_area_id = m_engine->CurrentAreaId()};
            } else if constexpr (std::is_same_v<T, PortalFieldPayload>) {
                const auto portal = m_engine->Map().ResolvePortalAtCell(p.cell_x, p.cell_y, m_engine->Flags());
                if (!portal.has_value()) return {.allowed = false, .reason = FieldRejectReason::NoPortalAtCell};
                return {.allowed = true,
                        .projected_x_fixed = portal->dest_x_fixed,
                        .projected_y_fixed = portal->dest_y_fixed,
                        .projected_area_id = portal->target_area_id};
            } else if constexpr (std::is_same_v<T, SpawnActorFieldPayload>) {
                if (!m_engine->Actors().CanSpawn()) {
                    return {.allowed = false, .reason = FieldRejectReason::ActorCapReached};
                }
                return {.allowed = true,
                        .projected_x_fixed = p.actor.x_fixed,
                        .projected_y_fixed = p.actor.y_fixed,
                        .projected_z = p.actor.PosZInt()};
            } else if constexpr (std::is_same_v<T, DespawnActorFieldPayload>) {
                if (m_engine->Actors().Find(p.handle) == nullptr) {
                    return {.allowed = false, .reason = FieldRejectReason::InvalidActor};
                }
                return {.allowed = true};
            } else if constexpr (std::is_same_v<T, RunSetupFieldPayload>) {
                return {.allowed = !p.stream.empty()};
            } else if constexpr (std::is_same_v<T, StepActorScriptFieldPayload>) {
                if (m_engine->Actors().Find(p.handle) == nullptr) {
                    return {.allowed = false, .reason = FieldRejectReason::InvalidActor};
                }
                return {.allowed = !p.bytecode.empty()};
            } else if constexpr (std::is_same_v<T, AdvanceScenarioFieldPayload>) {
                return {.allowed = true, .projected_area_id = p.area_id};
            } else if constexpr (std::is_same_v<T, CameraFieldPayload>) {
                return {.allowed = true, .projected_area_id = m_engine->CurrentAreaId()};
            }
        },
        m_payload);
}

FieldDelta FieldAction::Execute() {
    const ActionValidation val = Query();
    if (!val.allowed) {
        return FieldDelta{.executed = false, .reject_reason = val.reason};
    }

    FieldDelta delta{.executed = true, .scenario_id_after = m_engine->Sequencer().State().scenario_id};

    std::visit(
        [&](const auto& p) {
            using T = std::decay_t<decltype(p)>;
            if constexpr (std::is_same_v<T, WalkFieldPayload>) {
                FieldPartyMember& leader = *m_engine->Leader();
                const u8 speed = p.dash ? kWalkSpeedDash : kWalkSpeedNormal;
                leader.facing = p.facing & 7u;
                leader.speed_index = speed;
                const WalkVelocityPlan plan = m_engine->ComputeWalkVelocity(leader, leader.facing, speed, false);
                leader.vel_x = plan.vel_x;
                leader.vel_y = plan.vel_y;
                leader.vel_z = plan.vel_z;
                leader.timer = plan.timer;
                leader.motion_mode = MemberMotionMode::Walking;

                if ((m_engine->GameFlags() & kGameFlagScrollLock) == 0u) {
                    m_engine->Camera().ConfigureWalkScroll(leader.x_fixed, leader.y_fixed, plan.vel_x, plan.vel_y,
                                                           plan.vel_z, plan.timer, leader.facing,
                                                           plan.final_speed_index);
                }

                if (p.advance_full_step) {
                    leader.x_fixed = plan.dest_x_fixed;
                    leader.y_fixed = plan.dest_y_fixed;
                    leader.SetPosZInt(plan.dest_z);
                    leader.timer = 0u;
                    leader.motion_mode = MemberMotionMode::Idle;
                    m_engine->EvaluateFloorAndStatusStep(0u, delta.events);
                    for (usize i = 1u; i < m_engine->PartyMembers().size(); ++i) {
                        (void)m_engine->StepFollowerFollow(i);
                    }
                    if (auto portal = m_engine->TryResolvePortal(leader.CellX(), leader.CellY()); portal.has_value()) {
                        delta.events.transitions.push_back(*portal);
                    }
                }
                delta.new_x_fixed = leader.x_fixed;
                delta.new_y_fixed = leader.y_fixed;
                delta.new_z = leader.PosZInt();
                delta.new_facing = leader.facing;
            } else if constexpr (std::is_same_v<T, JumpFieldPayload>) {
                FieldPartyMember& leader = *m_engine->Leader();
                leader.facing = p.facing & 7u;
                leader.jump_step = JumpSubStep::Start;
                for (u32 tick = 0u; tick < p.max_ticks; ++tick) {
                    if (!m_engine->StepJump(0u, delta.events)) break;
                }
                delta.new_x_fixed = leader.x_fixed;
                delta.new_y_fixed = leader.y_fixed;
                delta.new_z = leader.PosZInt();
                delta.new_facing = leader.facing;
            } else if constexpr (std::is_same_v<T, ClimbFieldPayload>) {
                FieldPartyMember& leader = *m_engine->Leader();
                (void)m_engine->StepLadderClimb(0u, p.op, delta.events);
                delta.new_x_fixed = leader.x_fixed;
                delta.new_y_fixed = leader.y_fixed;
                delta.new_z = leader.PosZInt();
                delta.new_facing = leader.facing;
            } else if constexpr (std::is_same_v<T, PersonalFieldPayload>) {
                delta.executed = m_engine->ExecutePersonalAction(p.form, p.roll_value, delta.events, delta.zenny_delta,
                                                                 delta.acquired_item_id);
                if (const auto* leader = m_engine->Leader()) {
                    delta.new_x_fixed = leader->x_fixed;
                    delta.new_y_fixed = leader->y_fixed;
                    delta.new_z = leader->PosZInt();
                    delta.new_facing = leader->facing;
                }
            } else if constexpr (std::is_same_v<T, InteractFieldPayload>) {
                const FieldPartyMember& leader = *m_engine->Leader();
                const i32 fx = leader.CellX() + kFacingCellSteps[leader.facing & 7u].x;
                const i32 fy = leader.CellY() + kFacingCellSteps[leader.facing & 7u].y;
                if (p.search_cell &&
                    m_engine->TryCollectPickup(fx, fy, delta.events, delta.zenny_delta, delta.acquired_item_id)) {
                    delta.new_x_fixed = fx << kCoordShift;
                    delta.new_y_fixed = fy << kCoordShift;
                } else if (const auto slot = m_engine->Actors().FindActorSlotInRange(
                               fx << kCoordShift, fy << kCoordShift, leader.PosZInt(), 0)) {
                    const FieldActorRecord* npc = m_engine->Actors().FindBySlot(*slot);
                    delta.events.dialogues.push_back(DialogueTrigger{
                        .message_id = npc != nullptr ? npc->message_id : u16{0u},
                        .actor_slot = *slot,
                        .facing = static_cast<u8>((leader.facing ^ 4u) & 7u),
                    });
                } else {
                    delta.executed = false;
                    delta.reject_reason = FieldRejectReason::AlreadyCollected;
                }
            } else if constexpr (std::is_same_v<T, SwitchLeaderFieldPayload>) {
                std::swap(m_engine->PartyMembers()[0u], m_engine->PartyMembers()[p.target_slot]);
                m_engine->PartyMembers()[0u].slot = 0u;
                m_engine->PartyMembers()[p.target_slot].slot = static_cast<u32>(p.target_slot);
                if (m_engine->Services().party != nullptr &&
                    p.target_slot < m_engine->Services().party->field_order.size()) {
                    std::swap(m_engine->Services().party->field_order[0u],
                              m_engine->Services().party->field_order[p.target_slot]);
                }
                delta.new_x_fixed = m_engine->Leader()->x_fixed;
                delta.new_y_fixed = m_engine->Leader()->y_fixed;
                delta.new_z = m_engine->Leader()->PosZInt();
                delta.new_facing = m_engine->Leader()->facing;
            } else if constexpr (std::is_same_v<T, PortalFieldPayload>) {
                if (auto req = m_engine->TryResolvePortal(p.cell_x, p.cell_y); req.has_value()) {
                    delta.new_x_fixed = req->dest_x_fixed;
                    delta.new_y_fixed = req->dest_y_fixed;
                    delta.new_facing = req->dest_facing;
                    delta.events.transitions.push_back(*req);
                } else {
                    delta.executed = false;
                    delta.reject_reason = FieldRejectReason::TriggerCancelled;
                }
            } else if constexpr (std::is_same_v<T, SpawnActorFieldPayload>) {
                delta.spawned_actor = m_engine->Actors().Spawn(p.actor);
                delta.executed = delta.spawned_actor.has_value();
                if (!delta.executed) delta.reject_reason = FieldRejectReason::ActorCapReached;
            } else if constexpr (std::is_same_v<T, DespawnActorFieldPayload>) {
                delta.executed = m_engine->Actors().Despawn(p.handle);
                if (!delta.executed) delta.reject_reason = FieldRejectReason::InvalidActor;
            } else if constexpr (std::is_same_v<T, RunSetupFieldPayload>) {
                ScriptRuntimeContext ctx = m_engine->MakeScriptContext(&delta.events);
                const AreaSetupResult res = AreaSetupVm::ExecuteStream(p.stream, ctx);
                delta.setup_actors_spawned = res.actors_spawned;
            } else if constexpr (std::is_same_v<T, StepActorScriptFieldPayload>) {
                FieldActorRecord* rec = m_engine->Actors().Find(p.handle);
                ScriptRuntimeContext ctx = m_engine->MakeScriptContext(&delta.events);
                u8 last_facing = rec->direction;
                for (u32 i = 0u; i < p.ticks; ++i) {
                    last_facing = ActorScriptVm::Step(*rec, p.bytecode, ctx);
                }
                m_engine->SetGameFlags(ctx.game_flags);
                m_engine->Sequencer().State().step = static_cast<i8>(ctx.scenario_step);
                delta.new_x_fixed = rec->x_fixed;
                delta.new_y_fixed = rec->y_fixed;
                delta.new_z = rec->PosZInt();
                delta.new_facing = last_facing;
            } else if constexpr (std::is_same_v<T, AdvanceScenarioFieldPayload>) {
                const u8 facing = m_engine->Leader() != nullptr ? m_engine->Leader()->facing : 0u;
                const auto trig = m_engine->Sequencer().EvaluateTriggers(m_engine->AreaTriggers(), p.area_id, p.cell_x,
                                                                         p.cell_y, facing);
                if (trig.cancelled_by_luau) {
                    delta.executed = false;
                    delta.reject_reason = FieldRejectReason::TriggerCancelled;
                } else if (p.apply_chapter_advance) {
                    m_engine->Sequencer().RequestChapterAdvance();
                    (void)m_engine->Sequencer().ApplyPendingChapterAdvance(m_engine->Flags(),
                                                                           m_engine->Services().phases);
                }
                delta.scenario_id_after = m_engine->Sequencer().State().scenario_id;
            } else if constexpr (std::is_same_v<T, CameraFieldPayload>) {
                switch (p.cue.kind) {
                case CameraCueKind::PanAngle:
                    m_engine->Camera().BeginPanAngle(p.cue.target_angle, p.cue.frames);
                    break;
                case CameraCueKind::PanZoom:
                    m_engine->Camera().BeginPanZoom(p.cue.target_angle, p.cue.target_offset_z, p.cue.frames);
                    break;
                case CameraCueKind::Shake:
                    m_engine->Camera().TriggerShake(p.cue.amplitude, p.cue.frames);
                    break;
                case CameraCueKind::UnlockScroll:
                    m_engine->SetGameFlags(static_cast<u16>(m_engine->GameFlags() & ~kGameFlagScrollLock));
                    break;
                default:
                    break;
                }
                delta.events.camera_cues.push_back(p.cue);
            }
        },
        m_payload);

    delta.scenario_id_after = m_engine->Sequencer().State().scenario_id;
    return delta;
}

} // namespace bof3::sim_field
