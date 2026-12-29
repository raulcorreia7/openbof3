#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/controller.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bof3::field {
namespace {

constexpr u8 kFacingMask = 7u;
constexpr u32 kSpinSwitchFrames = 4u;
constexpr f32 kCellFractionPerTickBase = 1.0f / 16.0f;

constexpr std::array<Vec2, 8> kFacingDirVec{{
    {-1.0f, -1.0f},
    {0.0f, -1.0f},
    {1.0f, -1.0f},
    {1.0f, 0.0f},
    {1.0f, 1.0f},
    {0.0f, 1.0f},
    {-1.0f, 1.0f},
    {-1.0f, 0.0f},
}};

[[nodiscard]] bool InAreaBounds(const FieldMap& area, i32 cx, i32 cz) noexcept {
    return cx >= 0 && cz >= 0 && std::cmp_less(cx, area.width) && std::cmp_less(cz, area.height);
}

struct JumpContext {
    FieldController* ctrl = nullptr;
    const FieldMap* area = nullptr;
};

} // namespace

void FieldController::StepLeaderSwitch() {
    if (!m_switch_active) return;
    if (m_switch_step == party_modes::SwitchStep::Gather) {
        for (usize i = 1u; i < m_party_count; ++i) {
            m_party[i].mode = party_modes::kSwitchMemberMode;
        }
        m_switch_step = party_modes::SwitchStep::SpinDarken;
        m_switch_timer = 0u;
    } else if (m_switch_step == party_modes::SwitchStep::SpinDarken) {
        ++m_switch_timer;
        if (m_switch_timer >= kSpinSwitchFrames) {
            m_switch_step = party_modes::SwitchStep::PlaceMembers;
        }
    } else if (m_switch_step == party_modes::SwitchStep::PlaceMembers) {
        if (m_party_count >= 2u) {
            const auto old_leader = m_party[0];
            for (usize i = 0u; i + 1u < m_party_count; ++i) {
                m_party[i] = m_party[i + 1u];
            }
            m_party[m_party_count - 1u] = old_leader;
            m_party[0].position = old_leader.position;
            m_party[0].position_precise = old_leader.position_precise;
            m_party[0].height_fixed = old_leader.height_fixed;
            m_party[0].heading_rad = old_leader.heading_rad;
            m_party[0].facing = old_leader.facing;
            ResetFollowerTrail();
            m_camera.SnapCut(m_party[0].position);
        }
        m_switch_timer = kSpinSwitchFrames;
        m_switch_step = party_modes::SwitchStep::SpinRestore;
    } else if (m_switch_step == party_modes::SwitchStep::SpinRestore) {
        if (m_switch_timer > 0u) --m_switch_timer;
        if (m_switch_timer == 0u) {
            for (usize i = 0u; i < m_party_count; ++i) {
                m_party[i].mode = 0u;
                m_party[i].tint = 0;
            }
            m_switch_step = party_modes::SwitchStep::End;
            m_switch_active = false;
        }
    }
}

void FieldController::StepJump(const FieldMap& area) {
    if (!m_jump_active) return;
    JumpContext ctx{.ctrl = this, .area = &area};

    const PartyJump::Effects fx{
        .ctx = &ctx,
        .begin =
            [](void* raw, u32) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c != nullptr && c->ctrl != nullptr) c->ctrl->m_jump_phase = PartyJump::Phase::Launch;
            },
        .animation = [](void*) -> i32 { return 1; },
        .approach = [](void* raw) -> PartyJump::Approach {
            auto* c = static_cast<JumpContext*>(raw);
            if (c == nullptr || c->ctrl == nullptr) return {0.0, 0.0, 1u, 1u};
            const Vec2 d = kFacingDirVec[c->ctrl->m_party[0].facing & kFacingMask];
            return {static_cast<f64>(d.x), static_cast<f64>(d.y), 2u, 1u};
        },
        .launch =
            [](void* raw, PartyJump::Flight f) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c == nullptr || c->ctrl == nullptr) return;
                c->ctrl->m_jump_vz = static_cast<i32>(f.rise);
                c->ctrl->m_jump_remaining = f.ticks;
                c->ctrl->m_jump_phase = PartyJump::Phase::Travel;
            },
        .travel =
            [](void* raw, bool drop, u32 rem) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c == nullptr || c->ctrl == nullptr) return;
                auto& leader = c->ctrl->m_party[0];
                const Vec2 dir = kFacingDirVec[leader.facing & kFacingMask];
                if (!drop) {
                    const Vec2 next = Vec2{leader.position.x, leader.position.z} + dir * kCellFractionPerTickBase;
                    if (c->area && FieldController::ClassifyCellTerrain(*c->area, ::core::math::FloorI32(next.x),
                                                                        ::core::math::FloorI32(next.y)) !=
                                       WalkStep::Terrain::Wall) {
                        leader.position.x = next.x;
                        leader.position.z = next.y;
                    }
                    leader.height_fixed += c->ctrl->m_jump_vz;
                    c->ctrl->m_jump_vz += c->ctrl->m_party_jump.rules.gravity;
                    leader.position.y = static_cast<f32>(leader.height_fixed) / kTileHeightScale;
                    leader.position_precise = DVec3{leader.position};
                }
                c->ctrl->m_jump_remaining = rem;
                if (drop) c->ctrl->m_jump_phase = PartyJump::Phase::Fall;
            },
        .fall =
            [](void* raw) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c == nullptr || c->ctrl == nullptr) return;
                c->ctrl->m_party[0].height_fixed += c->ctrl->m_jump_vz;
                c->ctrl->m_jump_vz += c->ctrl->m_party_jump.rules.gravity;
                const f32 wy = static_cast<f32>(c->ctrl->m_party[0].height_fixed) / static_cast<f32>(kTileHeightScale);
                c->ctrl->m_party[0].position.y = wy;
                c->ctrl->m_party[0].position_precise.y = static_cast<f64>(wy);
            },
        .height = [](void* raw) -> PartyJump::Height {
            auto* c = static_cast<JumpContext*>(raw);
            if (c == nullptr || c->ctrl == nullptr || c->area == nullptr) return {0, 0, 0};
            const auto& pos = c->ctrl->m_party[0].position;
            const i32 floor = FieldController::SampleCellHeightFixed(*c->area, static_cast<i32>(std::floor(pos.x)),
                                                                     static_cast<i32>(std::floor(pos.z)),
                                                                     c->ctrl->m_party[0].height_fixed);
            return {c->ctrl->m_party[0].height_fixed, floor, c->ctrl->m_jump_vz};
        },
        .land =
            [](void* raw, i32 floor, bool) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c == nullptr || c->ctrl == nullptr) return;
                c->ctrl->m_party[0].height_fixed = floor;
                const f32 wy = static_cast<f32>(floor) / static_cast<f32>(kTileHeightScale);
                c->ctrl->m_party[0].position.y = wy;
                c->ctrl->m_party[0].position_precise.y = static_cast<f64>(wy);
                c->ctrl->m_jump_phase = PartyJump::Phase::Land;
            },
        .animate = [](void*, bool) {},
        .walk = [](void*) -> i32 { return 0; },
        .release =
            [](void* raw) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c != nullptr && c->ctrl != nullptr) c->ctrl->m_jump_active = false;
            },
    };
    m_party_jump.update(m_party_jump.rules, m_jump_phase, m_jump_remaining, fx);
}

void FieldController::StepGather() {
    if (!m_party_gather.active) return;
    const PartyGather::State s{
        .count = static_cast<u32>(m_party_count),
        .leader = {static_cast<f64>(m_party[0].position.x), static_cast<f64>(m_party[0].position.z)},
        .forward = true,
        .skipped = false,
        .previous_skipped = false,
        .previous_ready = true,
        .leader_ready = true,
    };
    const auto plan = m_party_gather.Advance(s);
    if (plan.action != PartyGather::Action::Wait) {
        m_party_gather.slot = plan.next;
        for (usize i = 1u; i < m_party_count; ++i) {
            if (m_party_gather.mode == PartyGather::Mode::Ladder && i != plan.next - 1u) continue;
            m_party[i].position = m_party[0].position;
            m_party[i].position_precise = m_party[0].position_precise;
            m_party[i].height_fixed = m_party[0].height_fixed;
            m_party[i].heading_rad = m_party[0].heading_rad;
            m_party[i].facing = m_party[0].facing;
        }
        if (plan.complete) {
            m_party_gather.Stop();
            ResetFollowerTrail();
        }
    }
}

std::vector<PersonalActionHitResult> FieldController::StepPersonalAction(const FieldMap& area,
                                                                         const FieldInput& input) {
    if (input.personal_action && !m_personal_actions.HasActive()) {
        m_personal_actions.Spawn(m_party[0].form, m_party[0].position, m_party[0].facing);
    }
    if (!m_personal_actions.HasActive()) return {};
    const auto& entity = m_personal_actions.ActiveEntities().front();
    const Vec3 point = entity.position + entity.velocity;
    const Vec2 ahead_pos{point.x, point.z};
    const bool projectile = entity.kind == PersonalEntityKind::MomoCannon;
    if (!projectile && entity.forage_state.remaining != 1u)
        return m_personal_actions.Tick(m_sim_rng, m_rock_collision, m_field_forage, {});
    i32 ahead_code = 0;
    const i32 x = ::core::math::FloorI32(point.x);
    const i32 z = ::core::math::FloorI32(point.z);
    const bool inside = InAreaBounds(area, x, z);
    if (inside) {
        const usize index = static_cast<usize>(z) * area.width + static_cast<usize>(x);
        if (index < area.cell_codes.size()) ahead_code = area.cell_codes[index];
    }
    if (projectile && (!inside || ClassifyCellTerrain(area, x, z) == WalkStep::Terrain::Wall ||
                       SampleCellHeightFixed(area, x, z, m_party[0].height_fixed) >
                           m_party[0].height_fixed + RockCollision::kProjectileHeightMargin)) {
        m_personal_actions.Clear();
        return {};
    }
    Vec2 target = ahead_pos;
    if (entity.kind == PersonalEntityKind::RyuSlash || entity.kind == PersonalEntityKind::TeepoKick ||
        entity.kind == PersonalEntityKind::PecoHeadbutt) {
        FieldForage::Sweep(point.x, point.z, [&](f64 col, f64 row) {
            const auto cx = static_cast<i32>(col);
            const auto cz = static_cast<i32>(row);
            if (!InAreaBounds(area, cx, cz)) return false;
            const usize index = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
            if (index >= area.cell_codes.size()) return false;
            const u8 code = area.cell_codes[index];
            if (PersonalActionRules::ClassifyKickCell(code) == PersonalActionRules::KickCellKind::None) return false;
            ahead_code = code;
            target = Vec2{static_cast<f32>(col), static_cast<f32>(row)};
            return true;
        });
    }
    PersonalActionProbeContext probe{.target_cell_code = ahead_code};
    if (entity.kind == PersonalEntityKind::GarrPush && std::cmp_equal(ahead_code, BlockMotion::kBlockCode) &&
        TryPushRock(area, ahead_pos, m_party[0].facing, m_party[0].height_fixed)) {
        probe.has_pushable_rock = true;
    }
    for (const auto& p : area.placements) {
        const f32 dx = p.position.x - ahead_pos.x;
        const f32 dz = p.position.y - ahead_pos.y;
        const f32 reach = entity.radius + std::max(p.half_extent.x, p.half_extent.y);
        if ((dx * dx + dz * dz) > reach * reach) continue;
        if (p.kind == PlacementKind::Chest) {
            probe.has_locked_chest = true;
        }
        if (p.blocks_walk && p.kind == PlacementKind::Actor) {
            if (entity.kind == PersonalEntityKind::GarrPush &&
                TryPushRock(area, p.position, m_party[0].facing, m_party[0].height_fixed)) {
                probe.has_pushable_rock = true;
            }
            probe.has_destructible_target = true;
        }
    }
    auto hits = m_personal_actions.Tick(m_sim_rng, m_rock_collision, m_field_forage, probe);
    for (auto& hit : hits) hit.hit_cell = target;
    return hits;
}

} // namespace bof3::field
