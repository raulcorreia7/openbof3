#include "scena07_angel_tower.hpp"

#include <bof3/domain/scenario/fairy_dolphin.hpp>

namespace bof3::story::childhood {
namespace {

constexpr u32 kMsgTowerRequiresGarr = 16u;
constexpr f32 kTidalEntryX = 24.0f;
constexpr f32 kTidalHighY = 30.0f;
constexpr f32 kTidalInnerY = 18.0f;
constexpr f32 kAngelGarrFightX = 37.0f;
constexpr f32 kAngelGarrFightY = 28.5f;
constexpr f32 kDaunaMineTimeskipX = 144.0f;
constexpr f32 kDaunaMineTimeskipY = 85.0f;
constexpr f32 kUrkanTapaEntryX = 52.5f;
constexpr f32 kUrkanTapaEntryY = 20.0f;
constexpr f32 kUrkanMapEntryX = 53.0f;
constexpr f32 kUrkanMapEntryY = 35.0f;

u32 RunActiveAngelScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    if (state.scene == 2u) {
        domain::scenario::fairy_dolphin::StepFairyDolphin(host);
        bridge.Commit();
        return 1u;
    }
    return 0u;
}

void HandleTidalAndDolphin(ChapterState& state, TidalCavesState& tidal, AngelTowerTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case AngelTowerTrigger::TidalCavesToggleTide:
        tidal.ToggleTide();
        state.SetEventFlag(kAngelEventTidalCaves, &beat);
        state.ChangeArea(tidal.high_tide ? AreaId::TidalCavesInnerTidal : AreaId::TidalCavesInner, kTidalEntryX,
                         kTidalHighY, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case AngelTowerTrigger::TidalCavesEnterInner:
        if (!tidal.InnerGatePassable()) {
            state.StartDialogue(1u, "tidal_gate_flooded", &beat);
            beat.blocks_step = true;
            return;
        }
        state.SetEventFlag(kAngelEventTidalCaves, &beat);
        state.ChangeArea(AreaId::TidalCavesInner, kTidalEntryX, kTidalInnerY, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case AngelTowerTrigger::FairyDolphinBoss:
        state.SetFlag(kAngelFlagDolphinIntro, &beat);
        ChapterState::StartBattle(EncounterId::Dolphin, "fairy_dolphin", &beat);
        state.SetFlag(kAngelFlagDolphinDefeated, &beat);
        state.SetFlag(kAngelFlagDolphinCleared, &beat);
        break;
    default:
        break;
    }
}

void HandleTowerClimax(ChapterState& state, AngelTowerTrialState& trials, AngelTowerTrigger trigger,
                       ChapterBeat& beat) {
    switch (trigger) {
    case AngelTowerTrigger::AngelTowerTrialOne:
        if (!state.HasMember(PartyMember::Garr)) {
            state.StartDialogue(kMsgTowerRequiresGarr, "tower_requires_garr", &beat);
            beat.blocks_step = true;
            return;
        }
        trials.trial_one_passed = true;
        break;
    case AngelTowerTrigger::AngelTowerTrialTwo:
        if (!state.HasMember(PartyMember::Garr)) {
            state.StartDialogue(kMsgTowerRequiresGarr, "tower_requires_garr", &beat);
            beat.blocks_step = true;
            return;
        }
        trials.trial_two_passed = true;
        break;
    case AngelTowerTrigger::AngelTowerDoorOpen:
        if (!trials.DoorReady() || !state.HasMember(PartyMember::Garr)) {
            state.StartDialogue(kMsgTowerRequiresGarr, "tower_door_sealed", &beat);
            beat.blocks_step = true;
            return;
        }
        trials.door_opened = true;
        state.SetFlag(kAngelFlagTowerDoorOpen, &beat);
        state.ChangeArea(AreaId::AngelTowerGarrFight, kAngelGarrFightX, kAngelGarrFightY,
                         domain::scenario::kAreaEntryLoad, &beat);
        break;
    case AngelTowerTrigger::GarrConfrontation:
        if (!trials.door_opened) {
            state.StartDialogue(2u, "tower_door_not_opened", &beat);
            beat.blocks_step = true;
            return;
        }
        state.SetFlag(kAngelFlagGarrBattleStarted, &beat);
        ChapterState::StartBattle(EncounterId::GarrAngelTower, "garr_angel_tower", &beat);
        state.SetFlag(kAngelFlagGarrDefeated, &beat);
        break;
    case AngelTowerTrigger::ChildhoodClimaxTimeskip:
        if (!state.TestFlag(kAngelFlagGarrDefeated)) {
            state.StartDialogue(2u, "timeskip_requires_garr_duel", &beat);
            beat.blocks_step = true;
            return;
        }
        state.LeaveMember(PartyMember::NinaYoung, &beat);
        state.LeaveMember(PartyMember::Momo, &beat);
        state.LeaveMember(PartyMember::Peco, &beat);
        state.LeaveMember(PartyMember::Garr, &beat);
        state.timeskip_ready = true;
        beat.chapter_complete = true;
        beat.Emit({.kind = ChapterActionKind::AdvanceToTimeskip,
                   .id = kTimeskipChapter,
                   .aux = static_cast<u32>(AreaId::DaunaMineGarr),
                   .label = "timeskip"});
        state.ChangeArea(AreaId::DaunaMineGarr, kDaunaMineTimeskipX, kDaunaMineTimeskipY,
                         domain::scenario::kFacingRight, &beat);
        break;
    default:
        break;
    }
}

} // namespace

void TidalCavesState::ToggleTide() noexcept {
    high_tide = !high_tide;
    ++cycle_count;
}

bool IsAngelTowerArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::UrkanBattlefield:
    case AreaId::UrkanTapa:
    case AreaId::AngelTowerOutside:
    case AreaId::AngelTowerUpper:
    case AreaId::AngelTowerLower:
    case AreaId::AngelTowerGarrFight:
    case AreaId::UrkanTapaWorldMap:
    case AreaId::TidalCavesEntrance:
    case AreaId::TidalCavesOutside:
    case AreaId::TidalCavesInner:
    case AreaId::TidalCavesInnerTidal:
    case AreaId::FairyVillageDolphin:
    case AreaId::DaunaMineGarr:
        return true;
    default:
        return false;
    }
}

ChapterBeat TriggerAngelTower(ChapterState& state, AngelTowerProgress& progress, AngelTowerTrigger trigger) {
    state.chapter = ChapterId::AngelTower;
    ChapterBeat beat{.chapter = ChapterId::AngelTower, .scene = state.scene, .sub_step = state.sub_step};

    switch (trigger) {
    case AngelTowerTrigger::UrkanTapaArrive:
        state.SetFlag(kAngelFlagUrkanEntered, &beat);
        state.ChangeArea(AreaId::UrkanTapa, kUrkanTapaEntryX, kUrkanTapaEntryY, domain::scenario::kAreaEntryLoad,
                         &beat);
        break;
    case AngelTowerTrigger::UrkanTalkElder:
        state.SetFlag(kAngelFlagUrkanTalked, &beat);
        break;
    case AngelTowerTrigger::GrantGuildLetter:
        state.SetFlag(kAngelFlagGuildLetter, &beat);
        state.GrantItem(VitalItemId::GuildLetter, &beat);
        break;
    case AngelTowerTrigger::UrkanCamp:
        state.SetFlag(kAngelFlagUrkanCampDone, &beat);
        state.ChangeArea(AreaId::UrkanTapaWorldMap, kUrkanMapEntryX, kUrkanMapEntryY, domain::scenario::kFacingRight,
                         &beat);
        break;
    case AngelTowerTrigger::TidalCavesToggleTide:
    case AngelTowerTrigger::TidalCavesEnterInner:
    case AngelTowerTrigger::FairyDolphinBoss:
        HandleTidalAndDolphin(state, progress.tidal, trigger, beat);
        break;
    case AngelTowerTrigger::AngelTowerTrialOne:
    case AngelTowerTrigger::AngelTowerTrialTwo:
    case AngelTowerTrigger::AngelTowerDoorOpen:
    case AngelTowerTrigger::GarrConfrontation:
    case AngelTowerTrigger::ChildhoodClimaxTimeskip:
        HandleTowerClimax(state, progress.trials, trigger, beat);
        break;
    case AngelTowerTrigger::None:
        return beat;
    }

    beat.handled = true;
    return beat;
}

ChapterBeat StepAngelTower(ChapterState& state, AngelTowerProgress& progress, const StepInput& input) {
    state.chapter = ChapterId::AngelTower;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerAngelTower(state, progress, static_cast<AngelTowerTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::AngelTower, .scene = state.scene, .sub_step = state.sub_step};
    if (state.script_active) {
        DomainBridge bridge{};
        if (RunActiveAngelScript(state, bridge, beat) != 0u) {
            beat.handled = true;
            return beat;
        }
    }

    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::AngelTower), state.area_id,
                                                      input.phase, input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
