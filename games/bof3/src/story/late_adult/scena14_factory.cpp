#include "scena14_factory.hpp"

#include <algorithm>

namespace bof3::story::late_adult {
namespace {

bool ToggleCraneGrip(ContainerYardState& yard, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (!yard.holding_container) {
        if (yard.crane_x != yard.container_x || yard.crane_y != yard.container_y) return false;
        yard.holding_container = true;
        ctx.SetEventBoth(cb, kEventColonyCraneActive);
        return true;
    }
    yard.holding_container = false;
    yard.container_x = yard.crane_x;
    yard.container_y = yard.crane_y;
    ctx.ClearEventBoth(cb, kEventColonyCraneActive);
    if (yard.container_x == ContainerYardState::kTargetX && yard.container_y == ContainerYardState::kTargetY) {
        yard.gate_unlocked = true;
        yard.power_lock_released = true;
        ctx.SetEventBoth(cb, kEventColonyOverride);
    }
    return true;
}

bool TranslateCrane(ContainerYardState& yard, i32 dx, i32 dy) noexcept {
    const i32 next_x = std::clamp(yard.crane_x + dx, 0, ContainerYardState::kGridWidth - 1);
    const i32 next_y = std::clamp(yard.crane_y + dy, 0, ContainerYardState::kGridHeight - 1);
    if (next_x == yard.crane_x && next_y == yard.crane_y) return false;
    yard.crane_x = next_x;
    yard.crane_y = next_y;
    if (yard.holding_container) {
        yard.container_x = next_x;
        yard.container_y = next_y;
    }
    return true;
}

} // namespace

void FactoryChapter::Reset(FactoryState& state) noexcept {
    state = {};
}

bool FactoryChapter::MoveCrane(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                               CraneMove move) noexcept {
    bool moved = false;
    switch (move) {
    case CraneMove::Left:
        moved = TranslateCrane(state.yard, -1, 0);
        break;
    case CraneMove::Right:
        moved = TranslateCrane(state.yard, 1, 0);
        break;
    case CraneMove::Up:
        moved = TranslateCrane(state.yard, 0, -1);
        break;
    case CraneMove::Down:
        moved = TranslateCrane(state.yard, 0, 1);
        break;
    case CraneMove::GrabOrDrop:
        moved = ToggleCraneGrip(state.yard, ctx, cb);
        break;
    }
    if (moved) {
        ++state.yard.moves_taken;
        if (cb.play_se != nullptr) cb.play_se(cb.user, domain::scenario::AreaSe(0u));
    }
    return moved;
}

bool FactoryChapter::AdjustTeleporter(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                      i32 freq, i32 phase, i32 gain) noexcept {
    if (!state.yard.gate_unlocked) return false;
    state.teleporter.freq = freq;
    state.teleporter.phase = phase;
    state.teleporter.gain = gain;
    const bool matched = freq == TeleporterCalibration::kTargetFreq &&
                         phase == TeleporterCalibration::kTargetPhase &&
                         gain == TeleporterCalibration::kTargetGain;
    if (!matched) return false;
    state.teleporter.calibrated = true;
    state.teleporter.override_enabled = true;
    ctx.SetEventBoth(cb, kEventColonyCalibrated);
    return true;
}

bool FactoryChapter::HandleAreaEntry(FactoryState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                     u16 area_id, u8 cell_type) noexcept {
    if (area_id == kAreaContainerYard || area_id == kAreaFactoryOutside ||
        area_id == kAreaFactoryOutsideSecond || area_id == kAreaFactoryBlockRoom ||
        area_id == kAreaColonyOutside) {
        state.entered_factory = true;
        return true;
    }
    if (area_id != domain::scenario::kAreaOasis) return false;
    state.entered_oasis = true;
    if (!ctx.flags.Test(0x0Au) && cell_type == 0u) {
        ctx.cursor.step = 1;
        ctx.cursor.sub_step = 0u;
        ctx.cursor.timer = 1u;
        ctx.script_active = true;
        if (cb.run_scenario != nullptr) cb.run_scenario(cb.user, 1);
        if (cb.setup_party != nullptr) cb.setup_party(cb.user, 0);
    } else if (!ctx.flags.Test(0x0Bu) && cell_type == 0u) {
        ctx.cursor.step = 2;
        ctx.cursor.sub_step = 0u;
        ctx.cursor.timer = 60u;
        ctx.area_draw_flags = 0u;
        if (cb.run_scenario != nullptr) cb.run_scenario(cb.user, 2);
        if (cb.setup_party != nullptr) cb.setup_party(cb.user, 2);
    }
    return true;
}

ChapterStatus FactoryChapter::StepOasisArrival(FactoryState& state, LateAdultContext& ctx,
                                               const ChapterCallbacks& cb) noexcept {
    ScenarioBridge bridge{.ctx = &ctx, .cb = &cb};
    domain::scenario::Host host = bridge.MakeHost();
    const domain::scenario::desert_lift::OasisOps ops = bridge.MakeOasisOps();
    domain::scenario::desert_lift::StepOasis(host, ops);
    if (ctx.flags.Test(0x0Cu) && !ctx.script_active) {
        state.oasis_rest_done = true;
        state.ready_for_dragnier = state.teleporter.calibrated;
        return state.ready_for_dragnier ? ChapterStatus::Advance : ChapterStatus::Running;
    }
    return ChapterStatus::Running;
}

ChapterStatus FactoryChapter::Step(FactoryState& state, LateAdultContext& ctx,
                                   const ChapterCallbacks& cb) noexcept {
    if (state.entered_oasis && !state.oasis_rest_done) {
        return StepOasisArrival(state, ctx, cb);
    }
    if (state.yard.gate_unlocked && state.teleporter.calibrated && state.oasis_rest_done) {
        state.ready_for_dragnier = true;
        return ChapterStatus::Advance;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
