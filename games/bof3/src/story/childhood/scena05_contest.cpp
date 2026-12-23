#include "scena05_contest.hpp"

#include <bof3/domain/scenario/arena_entry.hpp>
#include <bof3/domain/scenario/emitai_match.hpp>
#include <bof3/domain/scenario/garr_match.hpp>

namespace bof3::story::childhood {
namespace {

void NoopVoid(void*) {}
i8 ZeroVoiceTarget(void*) {
    return 0;
}
i32 LeadPosX(void* user) {
    return domain::scenario::TileCoord(static_cast<DomainBridge*>(user)->lead_tile_x);
}
i32 LeadPosY(void* user) {
    return domain::scenario::TileCoord(static_cast<DomainBridge*>(user)->lead_tile_y);
}

u32 RunActiveContestScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::emitai_match::EmitaiOps emitai_ops{NoopVoid, NoopVoid, ZeroVoiceTarget};
    const domain::scenario::garr_match::GarrOps garr_ops{LeadPosX, LeadPosY};
    switch (state.scene) {
    case 19u:
        domain::scenario::arena_entry::StepPromptArenaEntry(host);
        break;
    case 20u:
        domain::scenario::arena_entry::StepSwapArenaPartner(host);
        break;
    case 21u:
        domain::scenario::emitai_match::StepEmitaiFight(host, emitai_ops);
        break;
    case 22u:
        domain::scenario::garr_match::StepGarrMatch(host, garr_ops);
        break;
    default:
        return 0u;
    }
    bridge.Commit();
    return 1u;
}

void HandlePreliminary(ChapterState& state, ContestTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case ContestTrigger::PreliminaryClaw:
        state.SetFlag(kContestFlagClawCleared, &beat);
        state.StartBattle(EncounterId::ContestClaw, "contest_claw", &beat);
        break;
    case ContestTrigger::PreliminaryCawer:
        state.SetFlag(kContestFlagCawerCleared, &beat);
        state.StartBattle(EncounterId::ContestCawer, "contest_cawer", &beat);
        break;
    case ContestTrigger::PreliminaryPatrio:
        state.SetFlag(kContestFlagPatrioCleared, &beat);
        state.SetFlag(kContestFlagPrelimsDone, &beat);
        state.StartBattle(EncounterId::ContestPatrio, "contest_patrio", &beat);
        break;
    default:
        break;
    }
}

void HandleMainArenaAndGorge(ChapterState& state, ContestTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case ContestTrigger::EmitaiMatch:
        state.SetFlag(kContestFlagEmitaiIntro, &beat);
        state.StartBattle(EncounterId::ContestEmitai, "contest_emitai", &beat);
        state.SetFlag(kContestFlagEmitaiCleared, &beat);
        break;
    case ContestTrigger::GarrMatch:
        state.SetFlag(kContestFlagGarrIntro, &beat);
        state.StartBattle(EncounterId::ContestGarr, "contest_garr", &beat);
        state.SetFlag(kContestFlagGarrDefeated, &beat);
        state.SetFlag(kContestFlagGarrCleared, &beat);
        break;
    case ContestTrigger::ContestEnding:
        state.SetFlag(kContestFlagEndingStarted, &beat);
        state.SetFlag(kContestFlagEndingPhase, &beat);
        state.JoinMember(PartyMember::NinaYoung, &beat);
        state.JoinMember(PartyMember::Momo, &beat);
        state.JoinMember(PartyMember::Peco, &beat);
        state.JoinMember(PartyMember::Garr, &beat);
        state.SetFlag(kContestFlagEndingComplete, &beat);
        state.ChangeArea(AreaId::MaekyssGorge, 29.0f, 52.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case ContestTrigger::GarrJoins:
        state.JoinMember(PartyMember::Garr, &beat);
        break;
    case ContestTrigger::MaekyssBully:
        state.StartBattle(EncounterId::Bully, "maekyss_bully", &beat);
        break;
    case ContestTrigger::MaekyssStallionBoss:
        state.StartBattle(EncounterId::Stallion, "balio_sunder_stallion", &beat);
        state.SetFlag(kMaekyssFlagStallionCleared, &beat);
        state.SetFlag(kMaekyssFlagBridgeCrossed, &beat);
        state.ChangeArea(AreaId::RhapalaEntrance, 44.0f, 82.0f, domain::scenario::kAreaEntryLoad, &beat);
        beat.chapter_complete = true;
        break;
    default:
        break;
    }
}

} // namespace

bool IsContestArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::ContestOuter:
    case AreaId::ContestFirstFight:
    case AreaId::ContestGarrFight:
    case AreaId::ContestEmitaiFight:
    case AreaId::MaekyssGorge:
    case AreaId::Cafe:
        return true;
    default:
        return false;
    }
}

ChapterBeat TriggerContest(ChapterState& state, ContestTrigger trigger) {
    state.chapter = ChapterId::Contest;
    ChapterBeat beat{.chapter = ChapterId::Contest, .scene = state.scene, .sub_step = state.sub_step};

    switch (trigger) {
    case ContestTrigger::RegisterContest:
        state.SetFlag(kContestFlagRegistered, &beat);
        state.ChangeArea(AreaId::ContestFirstFight, 72.0f, 7.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case ContestTrigger::SwapPartnerMomo:
        state.SetFlag(kContestFlagSwapMomo, &beat);
        state.ClearFlag(kContestFlagSwapPeco, &beat);
        state.LeaveMember(PartyMember::Peco, &beat);
        state.JoinMember(PartyMember::Momo, &beat);
        break;
    case ContestTrigger::SwapPartnerPeco:
        state.SetFlag(kContestFlagSwapPeco, &beat);
        state.ClearFlag(kContestFlagSwapMomo, &beat);
        state.LeaveMember(PartyMember::Momo, &beat);
        state.JoinMember(PartyMember::Peco, &beat);
        break;
    case ContestTrigger::PreliminaryClaw:
    case ContestTrigger::PreliminaryCawer:
    case ContestTrigger::PreliminaryPatrio:
        HandlePreliminary(state, trigger, beat);
        break;
    case ContestTrigger::EmitaiMatch:
    case ContestTrigger::GarrMatch:
    case ContestTrigger::ContestEnding:
    case ContestTrigger::GarrJoins:
    case ContestTrigger::MaekyssBully:
    case ContestTrigger::MaekyssStallionBoss:
        HandleMainArenaAndGorge(state, trigger, beat);
        break;
    case ContestTrigger::None:
        return beat;
    }

    beat.handled = true;
    return beat;
}

ChapterBeat StepContest(ChapterState& state, const StepInput& input) {
    state.chapter = ChapterId::Contest;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerContest(state, static_cast<ContestTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::Contest, .scene = state.scene, .sub_step = state.sub_step};
    if (state.script_active) {
        DomainBridge bridge{};
        bridge.lead_tile_x = static_cast<i32>(input.position.x);
        bridge.lead_tile_y = static_cast<i32>(input.position.y);
        if (RunActiveContestScript(state, bridge, beat) != 0u) {
            beat.handled = true;
            return beat;
        }
    }

    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::Contest), state.area_id, input.phase,
                                                      input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
