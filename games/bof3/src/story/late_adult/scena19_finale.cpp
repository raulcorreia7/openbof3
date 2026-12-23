#include "scena19_finale.hpp"

namespace bof3::story::late_adult {
namespace {

constexpr u16 kIrisHoldScale = 0x1F4u;
constexpr u16 kIrisFullScale = 0x4B0u;
constexpr u8 kEmblemFullAlpha = 0x80u;
constexpr i32 kFinaleSeqFadeTicks = 8;
constexpr i32 kEndGameSaveTileX = 0xB6;
constexpr i32 kEndGameSaveHalfY = 0x12;
constexpr i32 kCreditsXaTrack = 8;
constexpr i32 kClearSaveTileX = 15;
constexpr i32 kClearSaveHalfY = 33;
constexpr i32 kMyriaArenaTileX = 23;
constexpr i32 kMyriaArenaTileY = 18;
constexpr u8 kCollapseShakeShift = 4u;
constexpr u32 kFlagMyriaDefeated = 0x13u;
constexpr u32 kFlagCollapseLift = 0x16u;
constexpr u32 kSeCollapseBoom = 5u;
constexpr u32 kCollapsePulseRandSpan = 38u;
constexpr u32 kCollapsePulseBase = 42u;
constexpr i32 kLiftEscapeTileX = 8;
constexpr i32 kLiftEscapeTileY = 12;

void StepLiftWhiteOut(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (!state.white_out_done) {
        ctx.EmitUiMode(cb, kUiLongWhiteOut);
        if (cb.seq_fade_out != nullptr) {
            cb.seq_fade_out(cb.user, 0, 0, static_cast<i32>(domain::scenario::kBgmCueLevel), kFinaleSeqFadeTicks);
        }
        state.white_out_done = true;
        return;
    }
    if (LateAdultContext::WindowBusy(cb)) return;
    if (cb.seq_stop != nullptr) cb.seq_stop(cb.user, 0, 0);
    ctx.EmitUiMode(cb, kUiLongWhiteIn);
    ctx.EmitAreaChange(cb, kAreaEndGameSave, domain::scenario::TileCoord(kEndGameSaveTileX),
                       domain::scenario::TileHalfCoord(kEndGameSaveHalfY), domain::scenario::kFacingLeft);
    state.stage = FinaleStage::GoodEndingFlyover;
    ctx.EmitBgmPlay(cb, kBgmEndingFlyover);
}

void StepGoodEndingFlyover(FinaleState& state, LateAdultContext&, const ChapterCallbacks& cb) noexcept {
    if (LateAdultContext::WindowBusy(cb)) return;
    state.shake_active = false;
    if (cb.set_camera_shake != nullptr) cb.set_camera_shake(cb.user, false, 0u);
    if (cb.xa_start != nullptr) cb.xa_start(cb.user, kCreditsXaTrack, 1);
    state.credits.line_index = 0u;
    state.credits.scroll_px = 0u;
    state.credits.finished = false;
    state.stage = FinaleStage::CreditsRoll;
}

void StepCreditsRoll(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (!state.credits.finished) {
        (void)FinaleChapter::AdvanceCreditsLine(state.credits);
        return;
    }
    if (!LateAdultContext::XaIdle(cb)) return;
    ctx.EmitUiMode(cb, static_cast<i32>(domain::scenario::kUiLongFadeOut));
    ctx.EmitBgmPlay(cb, kBgmEpilogue);
    state.iris_scale = 0u;
    state.emblem_alpha = 0u;
    state.stage = FinaleStage::Epilogue;
}

void StepEpilogue(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (state.iris_scale < kIrisFullScale) {
        state.iris_scale = state.iris_scale < kIrisHoldScale ? kIrisHoldScale : kIrisFullScale;
        state.epilogue_iris_open = true;
        return;
    }
    if (state.emblem_alpha < kEmblemFullAlpha) {
        state.emblem_alpha = kEmblemFullAlpha;
        state.epilogue_emblem_shown = true;
        return;
    }
    if (!ctx.confirm_pressed) return;
    ctx.EmitUiMode(cb, static_cast<i32>(domain::scenario::kUiLongFadeOut));
    if (cb.seq_stop != nullptr) cb.seq_stop(cb.user, 0, 0);
    ctx.EmitMessage(cb, kMsgEpilogueEnd);
    state.good_ending_done = true;
    state.stage = FinaleStage::ClearSavePrompt;
}

ChapterStatus StepClearSavePrompt(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.stage = FinaleStage::Complete;
    if (state.open_clear_save) {
        ctx.SetEventBoth(cb, kEventClearSaveFlag);
        ctx.EmitBgmRequest(cb, kBgmClearSave);
        ctx.EmitAreaChange(cb, domain::scenario::kAreaDragnierSurface, domain::scenario::TileCoord(kClearSaveTileX),
                           domain::scenario::TileHalfCoord(kClearSaveHalfY), domain::scenario::kFacingRight);
        if (cb.request_clear_save != nullptr) cb.request_clear_save(cb.user);
        return ChapterStatus::OpenClearSave;
    }
    if (cb.request_mode != nullptr) cb.request_mode(cb.user, GameMode::Title);
    return ChapterStatus::ReturnToTitle;
}

} // namespace

void FinaleChapter::Reset(FinaleState& state, u32 credit_line_count) noexcept {
    state = {};
    state.credits.total_lines = credit_line_count;
}

void FinaleChapter::BeginFinalBoss(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.stage = FinaleStage::FinalBossBattle;
    state.myria_boss_started = true;
    ctx.EmitAreaChange(cb, kAreaMyriaStationMyriaFight, domain::scenario::TileCoord(kMyriaArenaTileX),
                       domain::scenario::TileCoord(kMyriaArenaTileY), domain::scenario::kAreaEntryLoad);
    ctx.EmitBattle(cb, kBattleMyria);
}

void FinaleChapter::ReportMyriaVictory(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    state.myria_boss_defeated = true;
    state.stage = FinaleStage::CollapseEscape;
    state.shake_active = true;
    state.shake_shift = kCollapseShakeShift;
    state.collapse_pulse_timer = 0u;
    ctx.SetFlagBoth(cb, kFlagMyriaDefeated);
    ctx.EmitBgmRequest(cb, kBgmEscape);
    if (cb.set_camera_shake != nullptr) cb.set_camera_shake(cb.user, true, state.shake_shift);
    if (cb.play_se != nullptr) cb.play_se(cb.user, domain::scenario::AreaSe(kSeCollapseBoom));
}

// Reproduces Scene_TickCollapsePulse from scena15/scenario_triggers.c deterministically.
void FinaleChapter::TickCollapsePulse(FinaleState& state, LateAdultContext& ctx) noexcept {
    if (state.collapse_pulse_timer == 0u) {
        ctx.vars.bytes[1] = 1u;
        state.collapse_pulse_timer =
            static_cast<u8>((ctx.NextRandomMod(kCollapsePulseRandSpan) + kCollapsePulseBase) / 2u);
        ++state.collapse_pulses;
    } else {
        --state.collapse_pulse_timer;
    }
}

bool FinaleChapter::AdvanceCreditsLine(CreditsRollState& credits) noexcept {
    if (credits.finished || credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    ++credits.scroll_px;
    if (credits.scroll_px >= CreditsRollState::kLineHeightPx) {
        credits.scroll_px = 0u;
        ++credits.line_index;
        if (credits.line_index >= credits.total_lines) {
            credits.finished = true;
            return true;
        }
    }
    return false;
}

void FinaleChapter::ChoosePostCreditsAction(FinaleState& state, bool open_clear_save) noexcept {
    state.open_clear_save = open_clear_save;
}

bool FinaleChapter::HandleAreaEntry(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                    u16 area_id) noexcept {
    if (area_id == kAreaMyriaStationMyriaFight && !state.myria_boss_defeated) {
        BeginFinalBoss(state, ctx, cb);
        return true;
    }
    if (area_id == domain::scenario::kAreaCaerXhanLiftRide && state.myria_boss_defeated) {
        state.stage = FinaleStage::LiftWhiteOut;
        return true;
    }
    if (area_id == kAreaEndGameSave) {
        state.stage = FinaleStage::GoodEndingFlyover;
        return true;
    }
    return false;
}

ChapterStatus FinaleChapter::Step(FinaleState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    switch (state.stage) {
    case FinaleStage::FinalBossIntro:
        BeginFinalBoss(state, ctx, cb);
        return ChapterStatus::Running;
    case FinaleStage::FinalBossBattle:
        return ChapterStatus::Running;
    case FinaleStage::CollapseEscape:
        TickCollapsePulse(state, ctx);
        ctx.SetFlagBoth(cb, kFlagCollapseLift);
        ctx.EmitAreaChange(cb, domain::scenario::kAreaCaerXhanLiftRide, domain::scenario::TileCoord(kLiftEscapeTileX),
                           domain::scenario::TileCoord(kLiftEscapeTileY),
                           domain::scenario::kAreaEntryLoad | domain::scenario::kFacingUpRight);
        state.stage = FinaleStage::LiftWhiteOut;
        return ChapterStatus::Running;
    case FinaleStage::LiftWhiteOut:
        StepLiftWhiteOut(state, ctx, cb);
        return ChapterStatus::Running;
    case FinaleStage::GoodEndingFlyover:
        StepGoodEndingFlyover(state, ctx, cb);
        return ChapterStatus::Running;
    case FinaleStage::CreditsRoll:
        StepCreditsRoll(state, ctx, cb);
        return ChapterStatus::Running;
    case FinaleStage::Epilogue:
        StepEpilogue(state, ctx, cb);
        return ChapterStatus::Running;
    case FinaleStage::ClearSavePrompt:
        return StepClearSavePrompt(state, ctx, cb);
    case FinaleStage::Complete:
        return state.open_clear_save ? ChapterStatus::OpenClearSave : ChapterStatus::ReturnToTitle;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
