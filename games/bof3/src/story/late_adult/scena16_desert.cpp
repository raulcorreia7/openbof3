#include "scena16_desert.hpp"

#include <algorithm>
#include <cmath>

namespace bof3::story::late_adult {
namespace {

constexpr i32 kOasisBeaconX = 0x1480;
constexpr i32 kOasisBeaconY = 0x1380;
constexpr i32 kCellFixedScale = 0x100;
constexpr i32 kSkyHorizonY = 0x5A;
constexpr i32 kNorthStarY = 0x2D;
constexpr i32 kOasisAngleBias = 0x633;
constexpr u32 kDesertHpDrainAmount = 12u;
constexpr u8 kDesertNinaFatigue = 9u;
constexpr u32 kDesertNinaHp = 1u;
constexpr f64 kPi = 3.14159265358979323846;

i32 ToCircleAngle(i32 dy, i32 dx) noexcept {
    const f64 radians = std::atan2(static_cast<f64>(dy), static_cast<f64>(dx));
    return static_cast<i32>(radians * (static_cast<f64>(kDesertCircleUnits) * 0.5 / kPi));
}

void AdvanceDesertClock(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    ++state.clock;
    if (state.clock == kDesertDayTick) {
        if (state.water_reserve > 0u) {
            state.water_reserve = static_cast<u16>(state.water_reserve + kDesertPhaseWaterBonus);
        }
        state.is_night = false;
        ctx.EmitMessage(cb, 5u);
    } else if (state.clock >= kDesertDayLength) {
        if (state.water_reserve > 0u) {
            state.water_reserve = static_cast<u16>(state.water_reserve + kDesertPhaseWaterBonus);
        }
        state.clock = 0u;
        state.is_night = true;
        ++state.days_elapsed;
        ctx.EmitMessage(cb, 6u);
    }
}

void ApplyWaterOrThirst(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (state.water_reserve > 0u) {
        const u16 drain = state.is_night ? kDesertNightWaterDrain : kDesertDayWaterDrain;
        state.water_reserve = state.water_reserve > drain ? static_cast<u16>(state.water_reserve - drain) : 0u;
        state.thirst_steps = 0u;
        state.drain_counter = 0u;
        if (state.water_reserve == 0u) {
            ctx.EmitMessage(cb, 1u);
        }
        return;
    }
    const u8 night_bonus = state.is_night ? 20u : 0u;
    const u8 threshold = static_cast<u8>(ctx.NextRandomMod(8u) + night_bonus + 7u);
    if (state.thirst_steps < threshold) {
        ++state.thirst_steps;
        return;
    }
    state.thirst_steps = 0u;
    if (state.drain_counter >= 4u) {
        state.drain_counter = 0u;
        ++state.fatigue_events;
        if (cb.add_party_fatigue != nullptr) cb.add_party_fatigue(cb.user, 1u);
    } else {
        ++state.drain_counter;
        ++state.hp_drains;
        if (cb.drain_party_hp != nullptr) cb.drain_party_hp(cb.user, kDesertHpDrainAmount);
    }
}

} // namespace

void DesertChapter::Reset(DesertState& state) noexcept {
    state = {};
}

DesertTimeOfDay DesertChapter::ClassifyTimeOfDay(u16 clock) noexcept {
    if (clock < kDesertDawnTick) return DesertTimeOfDay::Night;
    if (clock < kDesertDayTick) return DesertTimeOfDay::Dawn;
    if (clock < kDesertDuskTick) return DesertTimeOfDay::Day;
    return DesertTimeOfDay::Dusk;
}

// Reproduces the retail star projection from area189_13.c with deterministic math.
StarField DesertChapter::ComputeStarBearings(i32 cell_x, i32 cell_y, i32 camera_angle_z) noexcept {
    const i32 fx = cell_x * kCellFixedScale;
    const i32 fy = cell_y * kCellFixedScale;

    StarField stars{};
    stars.north = {
        .kind = StarKind::NorthStar,
        .screen_x = ((camera_angle_z + kNorthStarOffset) & kDesertCircleMask) * 5 / 16,
        .screen_y = kNorthStarY,
        .visible = true,
    };

    const i32 evening_y = fy / 85 - 1;
    stars.evening = {
        .kind = StarKind::EveningStar,
        .screen_x = ((camera_angle_z + kEveningStarOffset) & kDesertCircleMask) * 5 / 16,
        .screen_y = evening_y,
        .visible = evening_y >= 0 && evening_y < kSkyHorizonY,
    };

    const i32 fake_dy = std::abs(0x1400 - fy);
    i32 fake_y = (fake_dy * fake_dy) / 98304 + 8;
    if (cell_x >= 0x0F) {
        fake_y += (fx - 0xF00) / 25;
    }
    stars.fake = {
        .kind = StarKind::FakeStar,
        .screen_x = ((camera_angle_z + kFakeStarOffset) * 5 / 16) + (fy - kOasisBeaconX) / 17,
        .screen_y = fake_y,
        .visible = fake_y >= 0 && fake_y < kSkyHorizonY,
    };

    const i32 dist_x = std::min(std::abs(fx - kOasisBeaconX), 0x900);
    const i32 dist_y = std::min(std::abs(fy - kOasisBeaconY), 0x400);
    const i32 glow_y = std::max((0xD00 - (dist_x + dist_y)) / 43 + 0x14, 0x28);
    const i32 clamped_x = std::clamp(fx, 0xB00, 0x1E00);
    const i32 clamped_y = std::clamp(fy, 0xF00, 0x1800);
    const i32 bearing = camera_angle_z + ToCircleAngle(clamped_y - kOasisBeaconY, clamped_x - kOasisBeaconX) +
                        kOasisAngleBias;
    stars.oasis_glow = {
        .kind = StarKind::OasisGlow,
        .screen_x = (bearing & kDesertCircleMask) * 5 / 16,
        .screen_y = glow_y,
        .visible = glow_y < kSkyHorizonY,
    };
    return stars;
}

void DesertChapter::BeginCrossingFromOasis(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                           bool wait_for_night) noexcept {
    state.water_reserve = kDesertInitialWater;
    state.clock = wait_for_night ? 0u : kDesertDayTick;
    state.days_elapsed = 0u;
    state.is_night = wait_for_night;
    state.cell_x = 0x18;
    state.cell_y = 0x17;
    state.thirst_steps = 0u;
    state.drain_counter = 0u;
    ctx.EmitAreaChange(cb, kAreaDesertOfDeathMap, domain::scenario::TileCoord(0x1800),
                       domain::scenario::TileCoord(0xC00), domain::scenario::kFacingUpRight);
}

void DesertChapter::StepTravel(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb, i32 dx,
                               i32 dy) noexcept {
    if (state.manmo_triggered && !state.manmo_defeated) return;
    state.cell_x = std::clamp(state.cell_x + dx, kDesertMinX, kDesertMaxX);
    state.cell_y = std::clamp(state.cell_y + dy, kDesertMinY, kDesertMaxY);
    ++state.encounters_taken;
    AdvanceDesertClock(state, ctx, cb);
    ApplyWaterOrThirst(state, ctx, cb);

    if (!ctx.flags.Test(4u) && state.cell_x >= kDesertManmoMinX && state.cell_x <= kDesertManmoMaxX &&
        state.cell_y <= kDesertManmoMaxY) {
        state.manmo_triggered = true;
        ctx.script_active = true;
        ctx.EmitAreaChange(cb, kAreaDesertManmo, domain::scenario::TileCoord(41) + domain::scenario::kCoordHalf,
                           domain::scenario::TileCoord(22) + domain::scenario::kCoordHalf,
                           domain::scenario::kAreaEntryLoad);
        ctx.EmitBattle(cb, kBattleManmo);
    }
}

void DesertChapter::AnswerOasisReturnPrompt(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                            bool return_to_oasis) noexcept {
    state.oasis_prompt_open = false;
    if (!return_to_oasis) return;
    state.water_reserve = kDesertInitialWater;
    state.thirst_steps = 0u;
    state.drain_counter = 0u;
    ctx.EmitAreaChange(cb, domain::scenario::kAreaOasis, domain::scenario::TileHalfCoord(28),
                       domain::scenario::TileHalfCoord(20), domain::scenario::kFacingDown);
}

void DesertChapter::AnswerCampPrompt(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                     bool rest_at_camp) noexcept {
    state.camp_prompt_open = false;
    if (!rest_at_camp) return;
    state.clock = kDesertDayTick;
    state.is_night = false;
    state.water_reserve = kDesertInitialWater;
    ctx.SetEventBoth(cb, kEventDesertCampCleared);
    ctx.EmitAreaChange(cb, kAreaDesertEntranceCamp, domain::scenario::TileHalfCoord(26),
                       domain::scenario::TileCoord(28), domain::scenario::kAreaEntryLoad | domain::scenario::kFacingRight);
}

void DesertChapter::EncounterHoris(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.horis_encountered = true;
    ctx.SetEventBoth(cb, kEventDesertHorisSeen);
    ctx.SetFlagBoth(cb, 8u);
    ctx.EmitMessage(cb, kMsgHorisGuide);
    if (!state.rakda_meat_awarded) {
        state.rakda_meat_awarded = true;
        if (cb.grant_item != nullptr) {
            cb.grant_item(cb.user, domain::scenario::kItemCategoryItem, kItemRakdaMeat, 1u);
        }
    }
}

void DesertChapter::ReportManmoVictory(DesertState& state, LateAdultContext& ctx,
                                       const ChapterCallbacks& cb) noexcept {
    state.manmo_defeated = true;
    state.crossed_desert = true;
    ctx.SetFlagBoth(cb, 4u);
    ctx.SetFlagBoth(cb, 5u);
    ctx.SetFlagBoth(cb, 6u);
    ctx.script_active = false;
    if (cb.set_character_vital != nullptr) {
        cb.set_character_vital(cb.user, domain::scenario::kCharNinaAdult, kDesertNinaHp, kDesertNinaFatigue);
    }
    ctx.EmitAreaChange(cb, kAreaDesertCampFirst, domain::scenario::TileCoord(73), domain::scenario::TileCoord(13),
                       domain::scenario::kAreaEntryLoad | domain::scenario::kFacingUp);
}

bool DesertChapter::HandleAreaEntry(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                    u16 area_id) noexcept {
    if (area_id == kAreaDesertOfDeathMap) return true;
    if (area_id == kAreaDesertCampFirst || area_id == kAreaDesertCampSecond) {
        state.camp_prompt_open = true;
        return true;
    }
    if (area_id == kAreaDesertEntranceCamp) {
        state.oasis_prompt_open = true;
        return true;
    }
    if (area_id == kAreaDesertManmo && !state.manmo_defeated) {
        state.manmo_triggered = true;
        ctx.EmitBattle(cb, kBattleManmo);
        return true;
    }
    return false;
}

ChapterStatus DesertChapter::Step(DesertState& state, LateAdultContext&, const ChapterCallbacks&) noexcept {
    return state.crossed_desert ? ChapterStatus::Advance : ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
