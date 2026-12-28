#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/controller.hpp>

#include <array>
#include <cmath>
#include <utility>

namespace bof3::field {
namespace {

constexpr u8 kFacingMask = 7u;
constexpr u32 kSpinSwitchFrames = 4u;
constexpr u32 kSwitchCameraSpeed = 2u;
constexpr i32 kSwitchMaxStepHeight = 64;
constexpr f32 kCellFractionPerTickBase = 1.0f / 16.0f;
constexpr f32 kPersonalProbeRadiusSq = 2.25f;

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
            m_party[0].facing = old_leader.facing;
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
    (void)kSwitchCameraSpeed;
    (void)kSwitchMaxStepHeight;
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
                const Vec2 d = kFacingDirVec[c->ctrl->m_party[0].facing & kFacingMask];
                c->ctrl->m_party[0].position.x += d.x * kCellFractionPerTickBase;
                c->ctrl->m_party[0].position.z += d.y * kCellFractionPerTickBase;
                c->ctrl->m_jump_remaining = rem;
                if (drop) c->ctrl->m_jump_phase = PartyJump::Phase::Fall;
            },
        .fall =
            [](void* raw) {
                auto* c = static_cast<JumpContext*>(raw);
                if (c == nullptr || c->ctrl == nullptr) return;
                c->ctrl->m_jump_vz += c->ctrl->m_party_jump.rules.gravity;
                c->ctrl->m_party[0].height_fixed += c->ctrl->m_jump_vz;
                const f32 wy = static_cast<f32>(c->ctrl->m_party[0].height_fixed) / static_cast<f32>(kTileHeightScale);
                c->ctrl->m_party[0].position.y = wy;
                c->ctrl->m_party[0].position_precise.y = static_cast<f64>(wy);
            },
        .height = [](void* raw) -> PartyJump::Height {
            auto* c = static_cast<JumpContext*>(raw);
            if (c == nullptr || c->ctrl == nullptr || c->area == nullptr) return {0, 0, 0};
            const auto& pos = c->ctrl->m_party[0].position;
            const i32 floor = FieldController::SampleCellHeightFixed(*c->area, static_cast<i32>(std::floor(pos.x)),
                                                                     static_cast<i32>(std::floor(pos.z)));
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
            m_party[i].position = m_party[0].position;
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
    const Vec2 dir_ahead = kFacingDirVec[m_party[0].facing & kFacingMask];
    const Vec2 ahead_pos{m_party[0].position.x + dir_ahead.x, m_party[0].position.z + dir_ahead.y};
    const i32 ahead_cx = static_cast<i32>(std::floor(ahead_pos.x));
    const i32 ahead_cz = static_cast<i32>(std::floor(ahead_pos.y));
    i32 ahead_code = 0;
    if (InAreaBounds(area, ahead_cx, ahead_cz)) {
        const usize idx = static_cast<usize>(ahead_cz) * area.width + static_cast<usize>(ahead_cx);
        if (idx < area.cell_codes.size()) {
            ahead_code = static_cast<i32>(area.cell_codes[idx]);
        }
    }

    PersonalActionProbeContext probe{.target_cell_code = ahead_code};
    if (std::cmp_equal(ahead_code, BlockMotion::kBlockCode) &&
        TryPushRock(area, ahead_pos, m_party[0].facing, m_party[0].height_fixed)) {
        probe.has_pushable_rock = true;
    }
    for (const auto& p : area.placements) {
        const f32 dx = p.position.x - ahead_pos.x;
        const f32 dz = p.position.y - ahead_pos.y;
        if ((dx * dx + dz * dz) > kPersonalProbeRadiusSq) continue;
        if (p.kind == PlacementKind::Chest) {
            probe.has_locked_chest = true;
        }
        if (p.blocks_walk && p.kind == PlacementKind::Actor) {
            if (TryPushRock(area, p.position, m_party[0].facing, m_party[0].height_fixed)) {
                probe.has_pushable_rock = true;
            }
            probe.has_destructible_target = true;
        }
    }
    return m_personal_actions.Tick(m_sim_rng, m_rock_collision, m_field_forage, probe);
}

} // namespace bof3::field
