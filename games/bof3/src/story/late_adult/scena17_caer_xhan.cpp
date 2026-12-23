#include "scena17_caer_xhan.hpp"

namespace bof3::story::late_adult {
namespace {

constexpr u32 kFlagCaerXhanPowerRestored = 0x35u;
constexpr u32 kFlagCaerXhanLiftDone = 0x11u;
constexpr i8 kLiftStartStep = 4;
constexpr u8 kLiftStartSubStep = 10u;
constexpr i32 kLiftPartyPreset = 3;

} // namespace

void CaerXhanChapter::Reset(CaerXhanState& state) noexcept {
    state = {};
}

void CaerXhanChapter::RestorePower(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.power_restored = true;
    state.lock_released = true;
    ctx.SetFlagBoth(cb, kFlagCaerXhanPowerRestored);
    ctx.SetEventBoth(cb, kEventLiftUnlocked);
}

void CaerXhanChapter::BeginLiftSequence(CaerXhanState& state, LateAdultContext& ctx,
                                        const ChapterCallbacks& cb) noexcept {
    state.entered_city = true;
    state.lift_started = true;
    ctx.cursor.step = kLiftStartStep;
    ctx.cursor.sub_step = kLiftStartSubStep;
    ctx.script_active = true;
    if (cb.setup_party != nullptr) cb.setup_party(cb.user, kLiftPartyPreset);
}

void CaerXhanChapter::NotifyLiftScrollWrap(CaerXhanState& state, LateAdultContext&,
                                           const ChapterCallbacks& cb) noexcept {
    if (state.camera_x == kLiftScrollWrapStartX) {
        state.camera_x = kLiftScrollWrapResetX;
        state.lift_ride_wrapped = true;
        ++state.wrap_count;
        if (cb.wrap_lift_scroll != nullptr) cb.wrap_lift_scroll(cb.user);
    }
}

bool CaerXhanChapter::HandleAreaEntry(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                      u16 area_id) noexcept {
    if (area_id == kAreaCaerXhanHoneyRoom) {
        state.entered_city = true;
        state.honey_room_visited = true;
        ctx.SetFlagBoth(cb, kFlagCaerXhanPowerRestored);
        return true;
    }
    if (area_id == kAreaCaerXhanLock) {
        state.entered_city = true;
        RestorePower(state, ctx, cb);
        return true;
    }
    if (area_id == domain::scenario::kAreaCaerXhanLiftArea || area_id == domain::scenario::kAreaCaerXhanLiftRide) {
        state.entered_city = true;
        state.lift_started = true;
        return true;
    }
    if (area_id == domain::scenario::kAreaMyriaStationWorkers) {
        state.arrived_myria_station = true;
        return true;
    }
    return false;
}

ChapterStatus CaerXhanChapter::Step(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (!state.lift_started) return ChapterStatus::Running;
    ScenarioBridge bridge{.ctx = &ctx, .cb = &cb};
    domain::scenario::Host host = bridge.MakeHost();
    const domain::scenario::desert_lift::LiftOps ops = ScenarioBridge::MakeLiftOps();
    domain::scenario::desert_lift::StepCaerXhanLift(host, ops);
    if (ctx.flags.Test(kFlagCaerXhanLiftDone) && ctx.last_area_id == domain::scenario::kAreaMyriaStationWorkers) {
        state.arrived_myria_station = true;
        return ChapterStatus::Advance;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
