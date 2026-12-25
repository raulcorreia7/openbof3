#include <bof3/field/field_controller.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::field {
namespace {

constexpr u8 kFacingMask = 7u;
constexpr u32 kSpinSwitchFrames = 4u;
constexpr u32 kSwitchCameraSpeed = 2u;
constexpr i32 kSwitchMaxStepHeight = 64;
constexpr f32 kCellFractionPerTickBase = 1.0f / 16.0f;
constexpr f32 kFollowerFollowLerp = 0.2f;
constexpr u32 kEncounterRngByteMask = 0xFFu;

[[nodiscard]] bool InAreaBounds(const FieldMap& area, i32 cx, i32 cz) noexcept {
    return cx >= 0 && cz >= 0 && std::cmp_less(cx, area.width) && std::cmp_less(cz, area.height);
}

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

[[nodiscard]] WalkStep::Facing InputToFacing(i32 mx, i32 my) noexcept {
    if (mx < 0 && my < 0) return WalkStep::Facing::NorthWest;
    if (mx == 0 && my < 0) return WalkStep::Facing::North;
    if (mx > 0 && my < 0) return WalkStep::Facing::NorthEast;
    if (mx > 0 && my == 0) return WalkStep::Facing::East;
    if (mx > 0 && my > 0) return WalkStep::Facing::SouthEast;
    if (mx == 0 && my > 0) return WalkStep::Facing::South;
    if (mx < 0 && my > 0) return WalkStep::Facing::SouthWest;
    if (mx < 0 && my == 0) return WalkStep::Facing::West;
    return WalkStep::Facing::None;
}

struct RockMapContext {
    const FieldMap* area = nullptr;
};

i32 RockGridHook(void* ctx, i32 cx, i32 cy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return 0;
    return InAreaBounds(*rc->area, cx, cy) ? 1 : 0;
}

i32 RockHeightHook(void* ctx, i32 fx, i32 fy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return 0;
    const i32 cx = fx >> RockCollision::kFixedShift;
    const i32 cy = fy >> RockCollision::kFixedShift;
    if (!InAreaBounds(*rc->area, cx, cy)) {
        return 0;
    }
    const usize idx = static_cast<usize>(cy) * rc->area->width + static_cast<usize>(cx);
    if (idx < rc->area->corner_heights.size()) {
        return static_cast<i32>(std::lround(rc->area->corner_heights[idx][0] * FieldController::kTileHeightScale));
    }
    return 0;
}

i32 RockCellCodeHook(void* ctx, i32 cx, i32 cy) {
    const auto* rc = static_cast<const RockMapContext*>(ctx);
    if (rc == nullptr || rc->area == nullptr) return RockCollision::kCellCodeWall;
    if (!InAreaBounds(*rc->area, cx, cy)) {
        return RockCollision::kCellCodeWall;
    }
    const usize idx = static_cast<usize>(cy) * rc->area->width + static_cast<usize>(cx);
    if (idx < rc->area->cell_codes.size()) {
        return static_cast<i32>(rc->area->cell_codes[idx]);
    }
    if (idx < rc->area->cell_flags.size() && HasFlag(rc->area->cell_flags[idx], CellFlags::Blocked)) {
        return RockCollision::kCellCodeBlockedExact;
    }
    return 0;
}

i32 RockHeightProbeHook(void*, i32, i32, u32) {
    return 0;
}

// Thread-local bounce pointers for stateless C function-pointer rule callbacks.
thread_local const FieldMap* g_tls_area = nullptr;
thread_local const FieldController* g_tls_ctrl = nullptr;
thread_local FieldController* g_tls_mut_ctrl = nullptr;
thread_local sim::DeterministicRng* g_tls_rng = nullptr;
thread_local Vec2 g_tls_probe_pos{0.0f};
thread_local i32 g_tls_actor_height = 0;
thread_local i32 g_tls_next_height = 0;
thread_local bool g_tls_has_exit = false;
thread_local bool g_tls_has_input = false;
thread_local u32 g_tls_party_count = 1u;
thread_local const std::array<PartyMemberRuntime, kMaxFieldPartySlots>* g_tls_party = nullptr;
thread_local bool g_tls_switch_flag = false;
thread_local bool g_tls_interact_flag = false;
thread_local bool g_tls_personal_flag = false;

} // namespace

FieldController::FieldController(u64 sim_seed, sim::RngMode rng_mode) noexcept : m_sim_rng(sim_seed, rng_mode) {
    m_party[0].form = CharacterForm::RyuChild;
    m_party[0].active = true;
}

void FieldController::LoadArea(const FieldMap& area, Vec3 spawn_pos, u8 facing) {
    m_party[0].position = spawn_pos;
    m_party[0].facing = facing & kFacingMask;
    m_party[0].height_fixed = SampleCellHeightFixed(area, static_cast<i32>(std::floor(spawn_pos.x)),
                                                    static_cast<i32>(std::floor(spawn_pos.z)));
    for (usize i = 1u; i < m_party_count; ++i) {
        m_party[i].position = spawn_pos;
        m_party[i].facing = m_party[0].facing;
        m_party[i].height_fixed = m_party[0].height_fixed;
    }
    m_walk_ticks_remaining = 0u;
    m_jump_active = false;
    m_switch_active = false;
    m_party_gather.Stop();
    m_swirl.Reset();
    m_camera.Reset(spawn_pos);
    SetEncounterZone(m_encounter_base, m_encounter_cap, false);
}

void FieldController::SetParty(Span<const CharacterForm> forms) {
    m_party_count = std::clamp<usize>(forms.size(), 1u, kMaxFieldPartySlots);
    for (usize i = 0u; i < kMaxFieldPartySlots; ++i) {
        m_party[i].active = i < m_party_count;
        if (i < forms.size()) {
            m_party[i].form = forms[i];
        }
    }
}

void FieldController::SetEncounterZone(u32 base_steps, u32 variance_cap, bool keep_previous) {
    m_encounter_base = base_steps;
    m_encounter_cap = variance_cap;

    g_tls_rng = &m_sim_rng;
    g_tls_party_count = static_cast<u32>(m_party_count);
    g_tls_party = &m_party;

    const EncounterPacing::Providers providers{
        .random = []() -> u32 { return g_tls_rng != nullptr ? (g_tls_rng->NextU32() & kEncounterRngByteMask) : 0u; },
        .party_size = []() -> u32 { return g_tls_party_count; },
        .equipped = [](u32 slot, bool mantle) -> bool {
            if (g_tls_party == nullptr || slot >= kMaxFieldPartySlots) return false;
            return mantle ? (*g_tls_party)[slot].has_holy_mantle : (*g_tls_party)[slot].has_charm;
        },
    };
    const auto armed =
        m_encounter_pacing.arm(base_steps, variance_cap, m_encounter_progress.threshold, keep_previous, providers);
    m_encounter_progress.Arm(armed.steps);
    m_encounter_progress.steps = 0u;
}

void FieldController::BeginGather(PartyGather::Mode mode) {
    m_party_gather.begin(mode, {static_cast<f64>(m_party[0].position.x), static_cast<f64>(m_party[0].position.z)});
}

void FieldController::TriggerLeaderSwitch() {
    if (m_party_count <= 1u || m_switch_active) {
        return;
    }
    m_switch_active = true;
    m_switch_step = party_modes::SwitchStep::Gather;
    m_switch_timer = 0u;
}

void FieldController::TriggerJump() {
    if (m_jump_active) {
        return;
    }
    m_jump_active = true;
    m_jump_phase = PartyJump::Phase::Start;
    m_jump_remaining = 0u;
    m_jump_vz = 0;
}

WalkStep::Terrain FieldController::ClassifyCellTerrain(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (!InAreaBounds(area, cx, cz)) {
        return WalkStep::Terrain::Wall;
    }
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.cell_flags.size()) {
        const CellFlags f = area.cell_flags[idx];
        if (HasFlag(f, CellFlags::Blocked)) return WalkStep::Terrain::Wall;
        if (HasFlag(f, CellFlags::Ladder)) return WalkStep::Terrain::Ladder;
        if (HasFlag(f, CellFlags::Threshold)) return WalkStep::Terrain::Exit;
        if (HasFlag(f, CellFlags::Ledge)) return WalkStep::Terrain::Step;
    }
    return WalkStep::Terrain::Open;
}

i32 FieldController::SampleCellHeightFixed(const FieldMap& area, i32 cx, i32 cz) noexcept {
    if (!InAreaBounds(area, cx, cz)) {
        return 0;
    }
    const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
    if (idx < area.corner_heights.size()) {
        return static_cast<i32>(std::lround(area.corner_heights[idx][0] * kTileHeightScale));
    }
    return 0;
}

bool FieldController::TryPushRock(const FieldMap& area, Vec2 rock_pos, u8 direction, i32 rock_z) const noexcept {
    RockMapContext ctx{.area = &area};
    const Vec2 dir = kFacingDirVec[direction & kFacingMask];
    const i32 fx = static_cast<i32>(std::lround(rock_pos.x * static_cast<f32>(RockCollision::kFixedOne)));
    const i32 fy = static_cast<i32>(std::lround(rock_pos.y * static_cast<f32>(RockCollision::kFixedOne)));
    const i32 step_x = static_cast<i32>(std::lround(dir.x * static_cast<f32>(RockCollision::kHalfFixed)));
    const i32 step_y = static_cast<i32>(std::lround(dir.y * static_cast<f32>(RockCollision::kHalfFixed)));

    const RockCollision::AheadQuery query{
        .point =
            {
                .x = fx,
                .y = fy,
                .actor_z = rock_z,
                .velocity_x = step_x,
                .velocity_y = step_y,
                .direction = static_cast<u8>(direction & kFacingMask),
                .context = &ctx,
                .height_probe = RockHeightProbeHook,
                .grid = RockGridHook,
                .height_sample = RockHeightHook,
                .cell_code = RockCellCodeHook,
            },
        .step_x = step_x,
        .step_y = step_y,
    };
    return !m_rock_collision.blocked_ahead(nullptr, query, m_rock_collision);
}

WalkStep::Facing FieldController::ResolveUnstableCellExit(const FieldMap& area, Vec2 pos, i32 actor_height,
                                                          WalkStep::Facing start_facing) const noexcept {
    g_tls_area = &area;
    g_tls_ctrl = this;
    g_tls_probe_pos = pos;

    const CellWalk::Terrain terrain{
        .open = [](WalkStep::Facing f) -> bool {
            if (g_tls_area == nullptr || g_tls_ctrl == nullptr || f >= WalkStep::Facing::None) return false;
            const Vec2 d = kFacingDirVec[static_cast<usize>(f)];
            const i32 nx = static_cast<i32>(std::floor(g_tls_probe_pos.x + d.x));
            const i32 nz = static_cast<i32>(std::floor(g_tls_probe_pos.y + d.y));
            return FieldController::ClassifyCellTerrain(*g_tls_area, nx, nz) == WalkStep::Terrain::Open;
        },
        .neighbor = [](WalkStep::Facing f) -> CellWalk::Point {
            const Vec2 d = f < WalkStep::Facing::None ? kFacingDirVec[static_cast<usize>(f)] : Vec2{0.0f};
            return {static_cast<f64>(g_tls_probe_pos.x + d.x), static_cast<f64>(g_tls_probe_pos.y + d.y)};
        },
        .sample = [](CellWalk::Point p, WalkStep::Facing) -> CellWalk::Step {
            if (g_tls_area == nullptr || g_tls_ctrl == nullptr) return {};
            const i32 h = FieldController::SampleCellHeightFixed(*g_tls_area, static_cast<i32>(std::floor(p.x)),
                                                                 static_cast<i32>(std::floor(p.y)));
            return CellWalk::Step{.rise = h, .active = h > 0};
        },
        .floor = [](CellWalk::Point p) -> i32 {
            if (g_tls_area == nullptr || g_tls_ctrl == nullptr) return 0;
            return FieldController::SampleCellHeightFixed(*g_tls_area, static_cast<i32>(std::floor(p.x)),
                                                          static_cast<i32>(std::floor(p.y)));
        },
    };
    return m_cell_walk.choose(start_facing, actor_height, m_walk_step.rules.max_step, terrain);
}

void FieldController::StepLeaderSwitch() {
    if (!m_switch_active) {
        return;
    }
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
        // Rotate party order 0 -> 1 -> 2 -> 0 matching retail PlaceSwitchMembers.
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
        if (m_switch_timer > 0u) {
            --m_switch_timer;
        }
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
    if (!m_jump_active) {
        return;
    }
    g_tls_mut_ctrl = this;
    g_tls_area = &area;

    const PartyJump::Effects fx{
        .begin =
            [](u32) {
                if (g_tls_mut_ctrl != nullptr) g_tls_mut_ctrl->m_jump_phase = PartyJump::Phase::Launch;
            },
        .animation = []() -> i32 { return 1; },
        .approach = []() -> PartyJump::Approach {
            if (g_tls_mut_ctrl == nullptr) return {0.0, 0.0, 1u, 1u};
            const Vec2 d = kFacingDirVec[g_tls_mut_ctrl->m_party[0].facing & kFacingMask];
            return {static_cast<f64>(d.x), static_cast<f64>(d.y), 2u, 1u};
        },
        .launch =
            [](PartyJump::Flight f) {
                if (g_tls_mut_ctrl == nullptr) return;
                g_tls_mut_ctrl->m_jump_vz = static_cast<i32>(f.rise);
                g_tls_mut_ctrl->m_jump_remaining = f.ticks;
                g_tls_mut_ctrl->m_jump_phase = PartyJump::Phase::Travel;
            },
        .travel =
            [](bool drop, u32 rem) {
                if (g_tls_mut_ctrl == nullptr) return;
                const Vec2 d = kFacingDirVec[g_tls_mut_ctrl->m_party[0].facing & kFacingMask];
                g_tls_mut_ctrl->m_party[0].position.x += d.x * kCellFractionPerTickBase;
                g_tls_mut_ctrl->m_party[0].position.z += d.y * kCellFractionPerTickBase;
                g_tls_mut_ctrl->m_jump_remaining = rem;
                if (drop) g_tls_mut_ctrl->m_jump_phase = PartyJump::Phase::Fall;
            },
        .fall =
            []() {
                if (g_tls_mut_ctrl == nullptr) return;
                g_tls_mut_ctrl->m_jump_vz += g_tls_mut_ctrl->m_party_jump.rules.gravity;
                g_tls_mut_ctrl->m_party[0].height_fixed += g_tls_mut_ctrl->m_jump_vz;
            },
        .height = []() -> PartyJump::Height {
            if (g_tls_mut_ctrl == nullptr || g_tls_area == nullptr) return {0, 0, 0};
            const auto& pos = g_tls_mut_ctrl->m_party[0].position;
            const i32 floor = FieldController::SampleCellHeightFixed(*g_tls_area, static_cast<i32>(std::floor(pos.x)),
                                                                     static_cast<i32>(std::floor(pos.z)));
            return {g_tls_mut_ctrl->m_party[0].height_fixed, floor, g_tls_mut_ctrl->m_jump_vz};
        },
        .land =
            [](i32 floor, bool) {
                if (g_tls_mut_ctrl == nullptr) return;
                g_tls_mut_ctrl->m_party[0].height_fixed = floor;
                g_tls_mut_ctrl->m_jump_phase = PartyJump::Phase::Land;
            },
        .animate = [](bool) {},
        .walk = []() -> i32 { return 0; },
        .release =
            []() {
                if (g_tls_mut_ctrl != nullptr) g_tls_mut_ctrl->m_jump_active = false;
            },
    };
    m_party_jump.update(m_party_jump.rules, m_jump_phase, m_jump_remaining, fx);
}

void FieldController::StepGather() {
    if (!m_party_gather.active) {
        return;
    }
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
        }
    }
}

FieldTickReport FieldController::Tick(sim::SimWorld& world, const FieldMap& area, const FieldInput& input) {
    FieldTickReport report{};

    if (m_swirl.Active()) {
        m_swirl.Tick();
        report.battle_triggered = true;
        report.swirl_completed = m_swirl.Finished();
        m_camera.Tick({}, m_party[0].position);
        return report;
    }

    // 1. PartyWalk leader intent arbitration.
    g_tls_interact_flag = input.interact;
    g_tls_switch_flag = input.switch_leader;
    g_tls_personal_flag = input.personal_action;
    g_tls_has_input = (input.move_x != 0 || input.move_y != 0);

    const PartyWalk::Leader leader_probe{
        .request = [](u32 req) -> i32 {
            if (req == FieldRoutine::Switch && g_tls_switch_flag) return 1;
            if (req == FieldRoutine::Personal && g_tls_personal_flag) return 1;
            if (req == FieldRoutine::Interact && g_tls_interact_flag) return 1;
            return 0;
        },
        .turning = []() -> i32 { return 0; },
        .input = []() -> i32 { return g_tls_has_input ? 1 : 0; },
    };
    report.leader_intent = m_party_walk.leader(m_switch_active || m_jump_active, leader_probe);

    if (input.switch_leader && !m_switch_active) {
        TriggerLeaderSwitch();
    }
    if (m_switch_active) {
        StepLeaderSwitch();
        report.leader_switched = !m_switch_active;
    }

    if (input.jump && !m_jump_active) {
        TriggerJump();
    }
    if (m_jump_active) {
        StepJump(area);
        report.jump_active = m_jump_active;
    }

    if (m_party_gather.active) {
        StepGather();
        report.gather_active = m_party_gather.active;
    }

    // 2. Physical personal-action entities.
    if (input.personal_action && !m_personal_actions.HasActive()) {
        m_personal_actions.Spawn(world, m_party[0].form, m_party[0].position, m_party[0].facing);
    }
    const i32 leader_cx = static_cast<i32>(std::floor(m_party[0].position.x));
    const i32 leader_cz = static_cast<i32>(std::floor(m_party[0].position.z));
    const Vec2 dir_ahead = kFacingDirVec[m_party[0].facing & kFacingMask];
    const i32 ahead_cx = static_cast<i32>(std::floor(m_party[0].position.x + dir_ahead.x));
    const i32 ahead_cz = static_cast<i32>(std::floor(m_party[0].position.z + dir_ahead.y));
    i32 ahead_code = 0;
    if (InAreaBounds(area, ahead_cx, ahead_cz)) {
        const usize idx = static_cast<usize>(ahead_cz) * area.width + static_cast<usize>(ahead_cx);
        if (idx < area.cell_codes.size()) {
            ahead_code = static_cast<i32>(area.cell_codes[idx]);
        }
    }
    report.personal_hits =
        m_personal_actions.Tick(world, m_sim_rng, m_rock_collision, m_field_forage, true, ahead_code);

    // 3. WalkStep fixed-point tick movement (zero 3.6f/6.2f float speeds).
    if (m_walk_ticks_remaining > 0u) {
        m_party[0].position.x += m_walk_step_delta.x;
        m_party[0].position.z += m_walk_step_delta.y;
        --m_walk_ticks_remaining;
        report.moved = true;
        report.walk_action = WalkStep::Action::Walk;
        if (m_walk_ticks_remaining == 0u) {
            report.stepped_cell = true;
            ++m_encounter_progress.steps;
        }
    } else if (report.leader_intent == PartyWalk::Intent::TryStep) {
        const WalkStep::Facing facing = InputToFacing(input.move_x, input.move_y);
        if (facing < WalkStep::Facing::None) {
            m_party[0].facing = static_cast<u8>(facing);
            const Vec2 dir = kFacingDirVec[static_cast<usize>(facing)];
            const i32 target_cx = static_cast<i32>(std::floor(m_party[0].position.x + dir.x));
            const i32 target_cz = static_cast<i32>(std::floor(m_party[0].position.z + dir.y));
            const WalkStep::Terrain terrain = ClassifyCellTerrain(area, target_cx, target_cz);
            const u32 rate = input.dash ? kDashRate : kWalkRate;

            g_tls_actor_height = m_party[0].height_fixed;
            g_tls_next_height = SampleCellHeightFixed(area, target_cx, target_cz);
            g_tls_has_exit = (terrain == WalkStep::Terrain::Exit || terrain == WalkStep::Terrain::Ladder);

            const WalkStep::Attempt attempt{
                .terrain = terrain,
                .facing = facing,
                .rate = rate,
                .wide = false,
                .camera = false,
            };
            const WalkStep::Effects effects{
                .probe = [](u32, u32, bool) -> WalkStep::Hit { return WalkStep::Hit::Clear; },
                .sample = [](bool) -> WalkStep::Height {
                    const i32 delta = g_tls_next_height - g_tls_actor_height;
                    return {.floor = delta, .actor = g_tls_actor_height, .step = delta > 0};
                },
                .link = [](bool) -> WalkStep::Link { return {.found = g_tls_has_exit, .leader = true}; },
                .read_floor = []() {},
                .set_palette = []() -> bool { return false; },
                .play_exit = [](bool) {},
            };

            const auto decision = m_walk_step.advance(m_walk_step.rules, attempt, effects);
            report.walk_action = decision.action;
            report.walk_entry = decision.entry;

            if (decision.action == WalkStep::Action::Walk || decision.action == WalkStep::Action::Ladder) {
                const u32 ticks = std::max(1u, m_walk_step.rules.Duration(facing, rate));
                m_walk_step_delta = Vec2{dir.x / static_cast<f32>(ticks), dir.y / static_cast<f32>(ticks)};
                m_walk_ticks_remaining = ticks - 1u;
                m_party[0].position.x += m_walk_step_delta.x;
                m_party[0].position.z += m_walk_step_delta.y;
                m_party[0].height_fixed = g_tls_next_height;
                report.moved = true;
                if (m_walk_ticks_remaining == 0u) {
                    report.stepped_cell = true;
                    ++m_encounter_progress.steps;
                }
            }
        }
    }

    // 4. Follower trailing positions gated by PartyWalk::move.
    for (usize i = 1u; i < m_party_count; ++i) {
        const auto follower_act = m_party_walk.move(true, report.walk_action);
        if (follower_act == WalkStep::Action::Walk && report.moved) {
            const Vec3 target = m_party[i - 1u].position;
            m_party[i].position = m_party[i].position + (target - m_party[i].position) * kFollowerFollowLerp;
            m_party[i].facing = m_party[i - 1u].facing;
        }
    }

    // 5. EncounterPacing step distance & deterministic battle trigger (zero SplitMix64).
    if (report.stepped_cell && m_encounter_progress.threshold > 0u) {
        const u32 final_dist = m_encounter_pacing.FinalDistance(m_encounter_progress.steps, input.dash);
        const EncounterPacing::Approach approach{
            .distance = final_dist,
            .threshold = m_encounter_progress.threshold,
            .draw_time = m_draw_time,
            .blocked = false,
            .on_map = false,
            .hidden = false,
        };
        report.encounter_route = m_encounter_pacing.DecideRoute(approach, m_encounter_pacing.last_draw_time);
        if (report.encounter_route != EncounterPacing::Route::Wait) {
            (void)m_encounter_progress.Release();
            m_swirl.Start();
            report.battle_triggered = true;
        }
    }

    // 6. Retail AREA_CAMERA_STEP = 22 camera tick.
    (void)leader_cx;
    (void)leader_cz;
    m_camera.Tick(input.camera, m_party[0].position);
    return report;
}

} // namespace bof3::field
