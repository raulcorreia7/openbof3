#include "scena18_myria_station.hpp"

#include <array>

namespace bof3::story::late_adult {
namespace {

constexpr u16 kBadEndingFadeFrames = 32u;
constexpr i32 kBadEndingSeqFadeTicks = 8;
constexpr u32 kFlagChimeraDefeated = 0x0Fu;
constexpr u32 kFlagEdenEntered = 0x12u;
constexpr u32 kFlagRematchDefeated = 0x1Fu;
constexpr u32 kFlagCardKeyA = 0x31u;
constexpr i32 kChimeraArenaTileX = 22;
constexpr i32 kChimeraArenaTileY = 18;
constexpr i32 kEdenAcceptHalfX = 47;
constexpr i32 kEdenAcceptTileY = 33;
constexpr i32 kEdenAcceptEntry = 0x8C;
constexpr std::array<u8, 4> kEdenIntroOrder{8u, 2u, 5u, 4u};
constexpr std::array<u8, 4> kEdenReplyOrder{4u, 5u, 2u, 8u};

ChapterStatus StepBadEnding(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept {
    if (!state.bad_ending_grayscale_done) {
        if (state.grayscale_step < kBadEndingFadeFrames) {
            if (cb.apply_grayscale != nullptr) cb.apply_grayscale(cb.user, false);
            ++state.grayscale_step;
            return ChapterStatus::Running;
        }
        if (cb.apply_grayscale != nullptr) cb.apply_grayscale(cb.user, true);
        if (cb.seq_fade_out != nullptr) {
            cb.seq_fade_out(cb.user, 0, 0, static_cast<i32>(domain::scenario::kBgmCueLevel), kBadEndingSeqFadeTicks);
        }
        state.bad_ending_grayscale_done = true;
        return ChapterStatus::Running;
    }
    if (!state.bad_ending_message_shown) {
        if (cb.seq_stop != nullptr) cb.seq_stop(cb.user, 0, 0);
        ctx.EmitUiMode(cb, static_cast<i32>(domain::scenario::kUiLongFadeOut));
        ctx.area_draw_flags = 0u;
        ctx.EmitMessage(cb, kMsgBadEndingFinal);
        state.bad_ending_message_shown = true;
        return ChapterStatus::Running;
    }
    if (!ctx.start_pressed) return ChapterStatus::Running;
    state.bad_ending_complete = true;
    ctx.EmitUiMode(cb, static_cast<i32>(domain::scenario::kUiLongFadeOut));
    if (cb.request_mode != nullptr) cb.request_mode(cb.user, GameMode::Title);
    return ChapterStatus::BadEnding;
}

} // namespace

void MyriaStationChapter::Reset(MyriaStationState& state) noexcept {
    state = {};
}

u8 MyriaStationChapter::PickEdenSpeaker(Span<u8> order, const ChapterCallbacks& cb) noexcept {
    for (const u8 id : order) {
        if (cb.has_party_member != nullptr && cb.has_party_member(cb.user, id)) {
            return id;
        }
    }
    return domain::scenario::kCharRyuAdult;
}

void MyriaStationChapter::CollectCardKeyB(MyriaStationState& state, LateAdultContext& ctx,
                                          const ChapterCallbacks& cb) noexcept {
    state.card_key_b = true;
    if (cb.bgm_pause != nullptr) cb.bgm_pause(cb.user, ctx.bgm_id);
    if (cb.xa_start != nullptr) cb.xa_start(cb.user, 2, 1);
    if (cb.grant_vital_item != nullptr) cb.grant_vital_item(cb.user, kVitalItemCardKeyB);
    ctx.EmitMessage(cb, kMsgCardKeyB);
    if (cb.bgm_resume != nullptr) cb.bgm_resume(cb.user, ctx.bgm_id);
}

void MyriaStationChapter::CollectCardKeyA(MyriaStationState& state, LateAdultContext& ctx,
                                          const ChapterCallbacks& cb) noexcept {
    state.card_key_a = true;
    if (cb.bgm_pause != nullptr) cb.bgm_pause(cb.user, ctx.bgm_id);
    if (cb.xa_start != nullptr) cb.xa_start(cb.user, 2, 1);
    if (cb.grant_vital_item != nullptr) cb.grant_vital_item(cb.user, kVitalItemCardKeyA);
    ctx.EmitMessage(cb, kMsgCardKeyA);
    ctx.SetFlagBoth(cb, kFlagCardKeyA);
    if (cb.bgm_resume != nullptr) cb.bgm_resume(cb.user, ctx.bgm_id);
}

void MyriaStationChapter::TriggerChimera(MyriaStationState& state, LateAdultContext& ctx,
                                         const ChapterCallbacks& cb) noexcept {
    state.sector = MyriaSector::ChimeraLab;
    state.chimera_started = true;
    ctx.EmitAreaChange(cb, kAreaMyriaStationChimera, domain::scenario::TileCoord(kChimeraArenaTileX),
                       domain::scenario::TileCoord(kChimeraArenaTileY), domain::scenario::kAreaEntryLoad);
    ctx.EmitBattle(cb, kBattleChimera);
}

void MyriaStationChapter::ReportChimeraVictory(MyriaStationState& state, LateAdultContext& ctx,
                                               const ChapterCallbacks& cb) noexcept {
    state.chimera_defeated = true;
    ctx.SetFlagBoth(cb, kFlagChimeraDefeated);
    ctx.script_active = false;
}

void MyriaStationChapter::RunEdenFlashback(MyriaStationState& state, LateAdultContext& ctx,
                                           const ChapterCallbacks& cb) noexcept {
    state.sector = MyriaSector::EdenGardens;
    ctx.SetEventBoth(cb, kEventEdenEntered);
    ctx.EmitBgmPlay(cb, kBgmEden);
    (void)PickEdenSpeaker(kEdenIntroOrder, cb);
    state.eden_reply_speaker = PickEdenSpeaker(kEdenReplyOrder, cb);
    state.eden_flashback_done = true;
    ctx.SetFlagBoth(cb, kFlagEdenEntered);
}

void MyriaStationChapter::TriggerArwan(MyriaStationState& state, LateAdultContext& ctx,
                                       const ChapterCallbacks& cb) noexcept {
    state.sector = MyriaSector::Laboratory;
    state.arwan_started = true;
    ctx.EmitBattle(cb, kBattleArwan);
}

void MyriaStationChapter::ReportArwanVictory(MyriaStationState& state) noexcept {
    state.arwan_defeated = true;
    state.sector = MyriaSector::TeepoHall;
}

void MyriaStationChapter::TriggerTeepoAndRematch(MyriaStationState& state, LateAdultContext& ctx,
                                                 const ChapterCallbacks& cb) noexcept {
    state.sector = MyriaSector::TeepoHall;
    state.teepo_confronted = true;
    ctx.EmitMessage(cb, kMsgDragonLordIntro);
    state.party_restored_for_rematch = true;
    if (cb.restore_party != nullptr) cb.restore_party(cb.user);
    state.dragon_lord_rematch_started = true;
    ctx.EmitBattle(cb, kBattleDragonLord);
}

void MyriaStationChapter::ReportDragonLordRematchVictory(MyriaStationState& state, LateAdultContext& ctx,
                                                         const ChapterCallbacks& cb) noexcept {
    state.dragon_lord_rematch_defeated = true;
    state.sector = MyriaSector::MyriaChamber;
    ctx.SetFlagBoth(cb, kFlagRematchDefeated);
    ctx.EmitBgmRequest(cb, kBgmMyriaConfrontation);
    ctx.EmitMessage(cb, kMsgMyriaChoicePrompt);
}

void MyriaStationChapter::ChooseMyriaOffer(MyriaStationState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                           MyriaChoice choice) noexcept {
    state.choice = choice;
    if (choice == MyriaChoice::Accept) {
        ctx.SetFlagBoth(cb, kFlagEdenEntered);
        ctx.EmitAreaChange(cb, kAreaEdenTeepoFight, domain::scenario::TileHalfCoord(kEdenAcceptHalfX),
                           domain::scenario::TileCoord(kEdenAcceptTileY), kEdenAcceptEntry);
        ctx.EmitMessage(cb, kMsgTeepoFade);
        state.grayscale_step = 0u;
    } else if (choice == MyriaChoice::Resist) {
        ctx.EmitBgmRequest(cb, kBgmMyriaFinal);
        ctx.EmitAreaChange(cb, kAreaMyriaStationMyriaFight, domain::scenario::TileCoord(kChimeraArenaTileX),
                           domain::scenario::TileCoord(kChimeraArenaTileY), domain::scenario::kAreaEntryLoad);
    }
}

bool MyriaStationChapter::HandleAreaEntry(MyriaStationState& state, LateAdultContext&, const ChapterCallbacks&,
                                          u16 area_id) noexcept {
    switch (area_id) {
    case domain::scenario::kAreaMyriaStationWorkers:
        state.sector = MyriaSector::Workers;
        return true;
    case kAreaMyriaStationMainHall:
    case kAreaMyriaStationHeal:
    case kAreaMyriaStationHeShells:
        state.sector = MyriaSector::MainHall;
        return true;
    case kAreaMyriaStationPlantRoom:
        state.sector = MyriaSector::PlantRoom;
        return true;
    case kAreaMyriaStationChimera:
        state.sector = MyriaSector::ChimeraLab;
        return true;
    case kAreaEdenTeepoFight:
        state.sector = MyriaSector::EdenGardens;
        return true;
    case kAreaMyriaStationAfterSamples:
        state.sector = MyriaSector::Laboratory;
        return true;
    case kAreaMyriaStationMyriaRoom:
    case kAreaMyriaStationMyriaFight:
        state.sector = MyriaSector::MyriaChamber;
        return true;
    default:
        return false;
    }
}

ChapterStatus MyriaStationChapter::Step(MyriaStationState& state, LateAdultContext& ctx,
                                        const ChapterCallbacks& cb) noexcept {
    if (state.choice == MyriaChoice::Accept) {
        return StepBadEnding(state, ctx, cb);
    }
    if (state.choice == MyriaChoice::Resist) {
        return ChapterStatus::Advance;
    }
    return ChapterStatus::Running;
}

} // namespace bof3::story::late_adult
