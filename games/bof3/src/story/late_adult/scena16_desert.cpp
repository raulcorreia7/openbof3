#include "scena16_desert.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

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
constexpr u32 kMsgDesertDaybreak = 5u;
constexpr u32 kMsgDesertNightfall = 6u;
constexpr u8 kThirstNightBonus = 20u;
constexpr u32 kThirstRandSpan = 8u;
constexpr u8 kThirstBaseSteps = 7u;
constexpr u8 kDrainsPerFatigue = 4u;
constexpr i32 kStarScreenNum = 5;
constexpr i32 kStarScreenDen = 16;
constexpr i32 kEveningStarDiv = 85;
constexpr i32 kFakeStarRefY = 0x1400;
constexpr i32 kFakeStarQuadDiv = 98304;
constexpr i32 kFakeStarBaseY = 8;
constexpr i32 kFakeStarEastCell = 0x0F;
constexpr i32 kFakeStarEastRefX = 0xF00;
constexpr i32 kFakeStarEastDiv = 25;
constexpr i32 kFakeStarScreenDiv = 17;
constexpr i32 kGlowMaxDistX = 0x900;
constexpr i32 kGlowMaxDistY = 0x400;
constexpr i32 kGlowDistBase = 0xD00;
constexpr i32 kGlowDiv = 43;
constexpr i32 kGlowBiasY = 0x14;
constexpr i32 kGlowMinY = 0x28;
constexpr i32 kGlowMinX = 0xB00;
constexpr i32 kGlowMaxX = 0x1E00;
constexpr i32 kGlowMinRefY = 0xF00;
constexpr i32 kGlowMaxRefY = 0x1800;
constexpr i32 kOasisStartCoordX = 0x1800;
constexpr i32 kOasisStartCoordY = 0xC00;
constexpr i32 kManmoSpawnTileX = 41;
constexpr i32 kManmoSpawnTileY = 22;
constexpr i32 kOasisReturnHalfX = 28;
constexpr i32 kOasisReturnHalfY = 20;
constexpr i32 kCampReturnHalfX = 26;
constexpr i32 kCampReturnTileY = 28;
constexpr i32 kCampClearTileX = 73;
constexpr i32 kCampClearTileY = 13;
constexpr u32 kFlagManmoCleared = 4u;
constexpr u32 kFlagManmoPostA = 5u;
constexpr u32 kFlagManmoPostB = 6u;
constexpr u32 kFlagHorisMet = 8u;

i32 ToCircleAngle(i32 dy, i32 dx) noexcept {
    const f64 radians = std::atan2(static_cast<f64>(dy), static_cast<f64>(dx));
    return static_cast<i32>(radians * (static_cast<f64>(kDesertCircleUnits) * 0.5 / std::numbers::pi));
}

void AdvanceDesertClock(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    ++state.clock;
    if (state.clock == kDesertDayTick) {
        if (state.water_reserve > 0u) {
            state.water_reserve = static_cast<u16>(state.water_reserve + kDesertPhaseWaterBonus);
        }
        state.is_night = false;
        ctx.EmitMessage(cb, kMsgDesertDaybreak);
    } else if (state.clock >= kDesertDayLength) {
        if (state.water_reserve > 0u) {
            state.water_reserve = static_cast<u16>(state.water_reserve + kDesertPhaseWaterBonus);
        }
        state.clock = 0u;
        state.is_night = true;
        ++state.days_elapsed;
        ctx.EmitMessage(cb, kMsgDesertNightfall);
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
    const u8 night_bonus = state.is_night ? kThirstNightBonus : 0u;
    const u8 threshold = static_cast<u8>(ctx.NextRandomMod(kThirstRandSpan) + night_bonus + kThirstBaseSteps);
    if (state.thirst_steps < threshold) {
        ++state.thirst_steps;
        return;
    }
    state.thirst_steps = 0u;
    if (state.drain_counter >= kDrainsPerFatigue) {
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
        .screen_x = ((camera_angle_z + kNorthStarOffset) & kDesertCircleMask) * kStarScreenNum / kStarScreenDen,
        .screen_y = kNorthStarY,
        .visible = true,
    };

    const i32 evening_y = fy / kEveningStarDiv - 1;
    stars.evening = {
        .kind = StarKind::EveningStar,
        .screen_x = ((camera_angle_z + kEveningStarOffset) & kDesertCircleMask) * kStarScreenNum / kStarScreenDen,
        .screen_y = evening_y,
        .visible = evening_y >= 0 && evening_y < kSkyHorizonY,
    };

    const i32 fake_dy = std::abs(kFakeStarRefY - fy);
    i32 fake_y = (fake_dy * fake_dy) / kFakeStarQuadDiv + kFakeStarBaseY;
    if (cell_x >= kFakeStarEastCell) {
        fake_y += (fx - kFakeStarEastRefX) / kFakeStarEastDiv;
    }
    stars.fake = {
        .kind = StarKind::FakeStar,
        .screen_x = ((camera_angle_z + kFakeStarOffset) * kStarScreenNum / kStarScreenDen) +
                    (fy - kOasisBeaconX) / kFakeStarScreenDiv,
        .screen_y = fake_y,
        .visible = fake_y >= 0 && fake_y < kSkyHorizonY,
    };

    const i32 dist_x = std::min(std::abs(fx - kOasisBeaconX), kGlowMaxDistX);
    const i32 dist_y = std::min(std::abs(fy - kOasisBeaconY), kGlowMaxDistY);
    const i32 glow_y = std::max((kGlowDistBase - (dist_x + dist_y)) / kGlowDiv + kGlowBiasY, kGlowMinY);
    const i32 clamped_x = std::clamp(fx, kGlowMinX, kGlowMaxX);
    const i32 clamped_y = std::clamp(fy, kGlowMinRefY, kGlowMaxRefY);
    const i32 bearing =
        camera_angle_z + ToCircleAngle(clamped_y - kOasisBeaconY, clamped_x - kOasisBeaconX) + kOasisAngleBias;
    stars.oasis_glow = {
        .kind = StarKind::OasisGlow,
        .screen_x = (bearing & kDesertCircleMask) * kStarScreenNum / kStarScreenDen,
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
    state.cell_x = kDesertInitialCellX;
    state.cell_y = kDesertInitialCellY;
    state.thirst_steps = 0u;
    state.drain_counter = 0u;
    ctx.EmitAreaChange(cb, kAreaDesertOfDeathMap, domain::scenario::TileCoord(kOasisStartCoordX),
                       domain::scenario::TileCoord(kOasisStartCoordY), domain::scenario::kFacingUpRight);
}

void DesertChapter::StepTravel(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb, i32 dx,
                               i32 dy) noexcept {
    if (state.manmo_triggered && !state.manmo_defeated) return;
    state.cell_x = std::clamp(state.cell_x + dx, kDesertMinX, kDesertMaxX);
    state.cell_y = std::clamp(state.cell_y + dy, kDesertMinY, kDesertMaxY);
    ++state.encounters_taken;
    AdvanceDesertClock(state, ctx, cb);
    ApplyWaterOrThirst(state, ctx, cb);

    if (!ctx.flags.Test(kFlagManmoCleared) && state.cell_x >= kDesertManmoMinX && state.cell_x <= kDesertManmoMaxX &&
        state.cell_y <= kDesertManmoMaxY) {
        state.manmo_triggered = true;
        ctx.script_active = true;
        ctx.EmitAreaChange(cb, kAreaDesertManmo,
                           domain::scenario::TileCoord(kManmoSpawnTileX) + domain::scenario::kCoordHalf,
                           domain::scenario::TileCoord(kManmoSpawnTileY) + domain::scenario::kCoordHalf,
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
    ctx.EmitAreaChange(cb, domain::scenario::kAreaOasis, domain::scenario::TileHalfCoord(kOasisReturnHalfX),
                       domain::scenario::TileHalfCoord(kOasisReturnHalfY), domain::scenario::kFacingDown);
}

void DesertChapter::AnswerCampPrompt(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                     bool rest_at_camp) noexcept {
    state.camp_prompt_open = false;
    if (!rest_at_camp) return;
    state.clock = kDesertDayTick;
    state.is_night = false;
    state.water_reserve = kDesertInitialWater;
    ctx.SetEventBoth(cb, kEventDesertCampCleared);
    ctx.EmitAreaChange(cb, kAreaDesertEntranceCamp, domain::scenario::TileHalfCoord(kCampReturnHalfX),
                       domain::scenario::TileCoord(kCampReturnTileY),
                       domain::scenario::kAreaEntryLoad | domain::scenario::kFacingRight);
}

void DesertChapter::EncounterHoris(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.horis_encountered = true;
    ctx.SetEventBoth(cb, kEventDesertHorisSeen);
    ctx.SetFlagBoth(cb, kFlagHorisMet);
    ctx.EmitMessage(cb, kMsgHorisGuide);
    if (!state.rakda_meat_awarded) {
        state.rakda_meat_awarded = true;
        if (cb.grant_item != nullptr) {
            cb.grant_item(cb.user, domain::scenario::kItemCategoryItem, kItemRakdaMeat, 1u);
        }
    }
}

void DesertChapter::ReportManmoVictory(DesertState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.manmo_defeated = true;
    state.crossed_desert = true;
    ctx.SetFlagBoth(cb, kFlagManmoCleared);
    ctx.SetFlagBoth(cb, kFlagManmoPostA);
    ctx.SetFlagBoth(cb, kFlagManmoPostB);
    ctx.script_active = false;
    if (cb.set_character_vital != nullptr) {
        cb.set_character_vital(cb.user, domain::scenario::kCharNinaAdult, kDesertNinaHp, kDesertNinaFatigue);
    }
    ctx.EmitAreaChange(cb, kAreaDesertCampFirst, domain::scenario::TileCoord(kCampClearTileX),
                       domain::scenario::TileCoord(kCampClearTileY),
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
