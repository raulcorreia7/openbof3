#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/field/field_controller.hpp>
#include <engine/sim/world.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::field {
namespace {

constexpr u8 kFacingMask = 7u;
constexpr u32 kEncounterRngByteMask = 0xFFu;
constexpr f64 kAnalogDeadzone = 1e-4;
constexpr f64 kTrailMinSampleDistSq = 0.0225;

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
    constexpr usize kGridStride = 3u;
    constexpr std::array<WalkStep::Facing, kGridStride * kGridStride> kTable{
        WalkStep::Facing::NorthWest, WalkStep::Facing::North, WalkStep::Facing::NorthEast,
        WalkStep::Facing::West,      WalkStep::Facing::None,  WalkStep::Facing::East,
        WalkStep::Facing::SouthWest, WalkStep::Facing::South, WalkStep::Facing::SouthEast,
    };
    usize col = 1u;
    if (mx < 0) {
        col = 0u;
    } else if (mx > 0) {
        col = 2u;
    }
    usize row = 1u;
    if (my < 0) {
        row = 0u;
    } else if (my > 0) {
        row = 2u;
    }
    return kTable[row * kGridStride + col];
}

thread_local sim::DeterministicRng* g_tls_rng = nullptr;
thread_local const FieldMap* g_tls_walk_area = nullptr;
thread_local i32 g_tls_target_cx = 0;
thread_local i32 g_tls_target_cz = 0;
thread_local i32 g_tls_actor_height = 0;
thread_local i32 g_tls_next_height = 0;
thread_local bool g_tls_has_exit = false;
thread_local bool g_tls_has_input = false;
thread_local u32 g_tls_party_count = 1u;
thread_local Span<const PartyMemberRuntime> g_tls_party{};
thread_local bool g_tls_switch_flag = false;
thread_local bool g_tls_interact_flag = false;
thread_local bool g_tls_personal_flag = false;

[[nodiscard]] bool HasBlockingPlacementAtCell(const FieldMap* area, i32 cx, i32 cz) noexcept {
    if (area == nullptr) return false;
    return std::ranges::any_of(area->placements, [cx, cz](const Placement& p) noexcept {
        if (!p.blocks_walk) return false;
        return static_cast<i32>(std::floor(p.position.x)) == cx && static_cast<i32>(std::floor(p.position.y)) == cz;
    });
}

} // namespace

FieldController::FieldController(u64 sim_seed, sim::RngMode rng_mode, bof3::core::PrecisionPolicy precision) noexcept
    : m_precision(precision), m_sim_rng(sim_seed, rng_mode) {
    m_party.resize(1u);
    m_party[0].form = CharacterForm::RyuChild;
    m_party[0].active = true;
    m_camera.SetPrecisionPolicy(precision);
}

void FieldController::SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept {
    m_precision = policy;
    m_camera.SetPrecisionPolicy(policy);
    if (m_precision.IsRetailParity()) {
        for (usize i = 0u; i < m_party_count; ++i) {
            m_party[i].position = m_precision.QuantizeVec3(m_party[i].position);
            m_party[i].position_precise =
                DVec3{static_cast<f64>(m_party[i].position.x), static_cast<f64>(m_party[i].position.y),
                      static_cast<f64>(m_party[i].position.z)};
        }
    }
}

void FieldController::LoadAreaPrecise(const FieldMap& area, DVec3 spawn_pos, u8 facing) {
    const DVec3 precise = m_precision.QuantizeDVec3(spawn_pos);
    const Vec3 pos_f32{static_cast<f32>(precise.x), static_cast<f32>(precise.y), static_cast<f32>(precise.z)};
    m_party[0].position_precise = precise;
    m_party[0].position = pos_f32;
    m_party[0].facing = facing & kFacingMask;
    const Vec2 dir = kFacingDirVec[m_party[0].facing];
    m_party[0].heading_rad = std::atan2(static_cast<f64>(dir.x), static_cast<f64>(dir.y));
    if (area.width > 0u && area.height > 0u) {
        if (m_precision.IsModernContinuous()) {
            const f64 walk_y = SampleWalkmeshHeight(area, precise.x, precise.z);
            m_party[0].position_precise.y = walk_y;
            m_party[0].position.y = static_cast<f32>(walk_y);
            m_party[0].height_fixed = static_cast<i32>(std::lround(walk_y * static_cast<f64>(kTileHeightScale)));
        } else {
            m_party[0].height_fixed = SampleCellHeightFixed(area, static_cast<i32>(std::floor(pos_f32.x)),
                                                            static_cast<i32>(std::floor(pos_f32.z)));
        }
    } else {
        m_party[0].height_fixed = static_cast<i32>(std::lround(precise.y * static_cast<f64>(kTileHeightScale)));
    }
    for (usize i = 1u; i < m_party_count; ++i) {
        m_party[i].position_precise = m_party[0].position_precise;
        m_party[i].position = m_party[0].position;
        m_party[i].facing = m_party[0].facing;
        m_party[i].heading_rad = m_party[0].heading_rad;
        m_party[i].height_fixed = m_party[0].height_fixed;
    }
    m_walk_ticks_remaining = 0u;
    m_continuous_step_accum = 0.0;
    m_jump_active = false;
    m_switch_active = false;
    m_party_gather.Stop();
    m_swirl.Reset();
    ResetFollowerTrail();
    if (m_precision.IsModernContinuous()) {
        m_camera.ResetPrecise(m_party[0].position_precise, static_cast<f64>(kAreaCameraRestYaw) * kPsxAngleToRadF64,
                              static_cast<f64>(kAreaCameraRestPitch) * kPsxAngleToRadF64);
    } else {
        m_camera.Reset(pos_f32);
    }
    SetEncounterZone(m_encounter_base, m_encounter_cap, false);
}

void FieldController::LoadArea(const FieldMap& area, Vec3 spawn_pos, u8 facing) {
    LoadAreaPrecise(area,
                    DVec3{static_cast<f64>(spawn_pos.x), static_cast<f64>(spawn_pos.y), static_cast<f64>(spawn_pos.z)},
                    facing);
}

void FieldController::SetParty(Span<const CharacterForm> forms) {
    const usize prev_count = m_party.size();
    const usize next_count = std::max<usize>(1u, forms.size());
    const PartyMemberRuntime leader_copy = prev_count > 0u ? m_party[0] : PartyMemberRuntime{};
    m_party.resize(next_count);
    m_party_count = next_count;
    for (usize i = 0u; i < next_count; ++i) {
        if (i >= prev_count) {
            m_party[i] = leader_copy;
        }
        m_party[i].active = true;
        if (i < forms.size()) m_party[i].form = forms[i];
    }
}

void FieldController::SetEncounterZone(u32 base_steps, u32 variance_cap, bool keep_previous) {
    m_encounter_base = base_steps;
    m_encounter_cap = variance_cap;

    g_tls_rng = &m_sim_rng;
    g_tls_party_count = static_cast<u32>(m_party_count);
    g_tls_party = Span<const PartyMemberRuntime>{m_party.data(), m_party_count};

    const EncounterPacing::Providers providers{
        .random = []() -> u32 { return g_tls_rng != nullptr ? (g_tls_rng->NextU32() & kEncounterRngByteMask) : 0u; },
        .party_size = []() -> u32 { return g_tls_party_count; },
        .equipped = [](u32 slot, bool mantle) -> bool {
            if (slot >= g_tls_party.size()) return false;
            return mantle ? g_tls_party[slot].has_holy_mantle : g_tls_party[slot].has_charm;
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
    if (m_party_count <= 1u || m_switch_active) return;
    m_switch_active = true;
    m_switch_step = party_modes::SwitchStep::Gather;
    m_switch_timer = 0u;
}

void FieldController::TriggerJump() {
    if (m_jump_active) return;
    m_jump_active = true;
    m_jump_phase = PartyJump::Phase::Start;
    m_jump_remaining = 0u;
    m_jump_vz = 0;
}

PartyWalk::Intent FieldController::EvaluateLeaderIntent(const FieldInput& input) {
    g_tls_interact_flag = input.interact;
    g_tls_switch_flag = input.switch_leader;
    g_tls_personal_flag = input.personal_action;
    const bool has_analog_input =
        m_precision.IsModernContinuous() && (std::abs(static_cast<f64>(input.analog_x)) >= kAnalogDeadzone ||
                                             std::abs(static_cast<f64>(input.analog_y)) >= kAnalogDeadzone);
    g_tls_has_input = (input.move_x != 0 || input.move_y != 0 || has_analog_input);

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
    return m_party_walk.leader(m_switch_active || m_jump_active, leader_probe);
}

void FieldController::StepRetailMovement(const FieldMap& area, const FieldInput& input, FieldTickReport& report) {
    if (m_walk_ticks_remaining > 0u) {
        m_party[0].position.x += m_walk_step_delta.x;
        m_party[0].position.z += m_walk_step_delta.y;
        m_party[0].position_precise =
            DVec3{static_cast<f64>(m_party[0].position.x), static_cast<f64>(m_party[0].position.y),
                  static_cast<f64>(m_party[0].position.z)};
        --m_walk_ticks_remaining;
        report.moved = true;
        report.walk_action = WalkStep::Action::Walk;
        if (m_walk_ticks_remaining == 0u) {
            report.stepped_cell = true;
            ++m_encounter_progress.steps;
        }
        return;
    }
    if (report.leader_intent != PartyWalk::Intent::TryStep) return;
    const WalkStep::Facing facing = InputToFacing(input.move_x, input.move_y);
    if (facing >= WalkStep::Facing::None) return;

    m_party[0].facing = static_cast<u8>(facing);
    const Vec2 dir = kFacingDirVec[static_cast<usize>(facing)];
    const i32 target_cx = static_cast<i32>(std::floor(m_party[0].position.x + dir.x));
    const i32 target_cz = static_cast<i32>(std::floor(m_party[0].position.z + dir.y));
    const WalkStep::Terrain terrain = ClassifyCellTerrain(area, target_cx, target_cz);
    const u32 rate = input.dash ? kDashRate : kWalkRate;

    g_tls_walk_area = &area;
    g_tls_target_cx = target_cx;
    g_tls_target_cz = target_cz;
    g_tls_actor_height = m_party[0].height_fixed;
    g_tls_next_height = SampleCellHeightFixed(area, target_cx, target_cz);
    g_tls_has_exit = (terrain == WalkStep::Terrain::Exit || terrain == WalkStep::Terrain::Ladder);

    const WalkStep::Attempt attempt{.terrain = terrain, .facing = facing, .rate = rate, .wide = false, .camera = false};
    const WalkStep::Effects effects{
        .probe = [](u32, u32, bool) -> WalkStep::Hit {
            return HasBlockingPlacementAtCell(g_tls_walk_area, g_tls_target_cx, g_tls_target_cz)
                       ? WalkStep::Hit::Blocked
                       : WalkStep::Hit::Clear;
        },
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
        m_party[0].position.y = static_cast<f32>(g_tls_next_height) / static_cast<f32>(kTileHeightScale);
        m_party[0].position_precise =
            DVec3{static_cast<f64>(m_party[0].position.x), static_cast<f64>(m_party[0].position.y),
                  static_cast<f64>(m_party[0].position.z)};
        report.moved = true;
        if (m_walk_ticks_remaining == 0u) {
            report.stepped_cell = true;
            ++m_encounter_progress.steps;
        }
    }
}

void FieldController::ResetFollowerTrail() noexcept {
    m_leader_trail.fill(m_party[0].position_precise);
    m_leader_facing_trail.fill(m_party[0].facing);
    m_trail_head = 0u;
    m_trail_count = 1u;
}

void FieldController::RecordLeaderTrailSample() noexcept {
    if (m_trail_count == 0u) {
        ResetFollowerTrail();
        return;
    }
    const DVec3& last = m_leader_trail[m_trail_head];
    const f64 dx = m_party[0].position_precise.x - last.x;
    const f64 dz = m_party[0].position_precise.z - last.z;
    if ((dx * dx + dz * dz) < kTrailMinSampleDistSq) return;
    m_trail_head = (m_trail_head + 1u) % kFollowerTrailCapacity;
    m_leader_trail[m_trail_head] = m_party[0].position_precise;
    m_leader_facing_trail[m_trail_head] = m_party[0].facing;
    if (m_trail_count < kFollowerTrailCapacity) ++m_trail_count;
}

void FieldController::UpdateFollowerPositions(const FieldTickReport& report) {
    if (report.moved) RecordLeaderTrailSample();
    if (m_trail_count == 0u) return;
    for (usize i = 1u; i < m_party_count; ++i) {
        const auto follower_act = m_party_walk.move(true, report.walk_action);
        if (follower_act != WalkStep::Action::Walk || !report.moved) continue;
        const usize offset = std::min(m_trail_count - 1u, i * kFollowerTrailSpacing);
        const usize sample_idx = (m_trail_head + kFollowerTrailCapacity - offset) % kFollowerTrailCapacity;
        const DVec3 sample = m_leader_trail[sample_idx];
        m_party[i].position_precise = sample;
        m_party[i].position = Vec3{static_cast<f32>(sample.x), static_cast<f32>(sample.y), static_cast<f32>(sample.z)};
        m_party[i].facing = m_leader_facing_trail[sample_idx];
        const Vec2 dir = kFacingDirVec[m_party[i].facing & kFacingMask];
        m_party[i].heading_rad = std::atan2(static_cast<f64>(dir.x), static_cast<f64>(dir.y));
    }
}

void FieldController::StepEncounterCheck(const FieldInput& input, FieldTickReport& report) {
    if (!report.stepped_cell || m_encounter_progress.threshold == 0u) return;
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

FieldTickReport FieldController::Tick(sim::SimWorld& world, const FieldMap& area, const FieldInput& input) {
    FieldTickReport report{};
    if (m_swirl.Active()) {
        m_swirl.Tick();
        report.battle_triggered = true;
        report.swirl_completed = m_swirl.Finished();
        m_camera.Tick({}, m_party[0].position);
        return report;
    }

    report.leader_intent = EvaluateLeaderIntent(input);
    if (input.switch_leader && !m_switch_active) TriggerLeaderSwitch();
    if (m_switch_active) {
        StepLeaderSwitch();
        report.leader_switched = !m_switch_active;
    }
    if (input.jump && !m_jump_active) TriggerJump();
    if (m_jump_active) {
        StepJump(area);
        report.jump_active = m_jump_active;
    }
    if (m_party_gather.active) {
        StepGather();
        report.gather_active = m_party_gather.active;
    }

    report.personal_hits = StepPersonalAction(world, area, input);
    for (const auto& hit : report.personal_hits) {
        if (hit.pushed_rock) report.pushed_rock = true;
    }
    if (m_precision.IsModernContinuous()) {
        if (report.leader_intent == PartyWalk::Intent::TryStep) StepContinuousMovement(world, area, input, report);
    } else {
        StepRetailMovement(area, input, report);
    }

    UpdateFollowerPositions(report);
    StepEncounterCheck(input, report);
    if (m_precision.IsModernContinuous()) {
        m_camera.TickPrecise(input.camera, m_party[0].position_precise);
    } else {
        m_camera.Tick(input.camera, m_party[0].position);
    }
    return report;
}

} // namespace bof3::field
