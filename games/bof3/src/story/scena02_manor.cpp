#include "scena02_manor.hpp"

#include <bof3/domain/scenario/bunyan_raid.hpp>
#include <bof3/domain/scenario/manor_courtyard.hpp>
#include <bof3/domain/scenario/manor_fights.hpp>
#include <bof3/domain/scenario/manor_infiltration.hpp>
#include <bof3/domain/scenario/mcneil_approach.hpp>
#include <bof3/domain/scenario/rooftop_confrontation.hpp>

namespace bof3::story::childhood {
namespace {

constexpr u32 kMsgAmalgamAfter = 41u;
constexpr u32 kMsgMcneilAfter = 56u;
constexpr u32 kMsgPoulWallet = 0x65u;
constexpr u32 kMsgGhostHall = 0x0Du;
constexpr u32 kMsgGhostVault = 0x0Eu;
constexpr u32 kSceneManorApproach = 2u;
constexpr u32 kSceneWallInfiltration = 4u;
constexpr u32 kSceneBoundaryWarning = 5u;
constexpr u32 kSceneCourtyardRetreat = 6u;
constexpr u32 kSceneGuardCapture = 7u;
constexpr u32 kSceneManorFight = 12u;
constexpr u32 kSceneGalleryFight = 13u;
constexpr u32 kSceneUpperFight = 14u;
constexpr u32 kSceneManorCutscene = 15u;
constexpr u32 kSceneManorRoof = 16u;
constexpr u32 kSceneBunyanRaid = 19u;
constexpr u32 kSceneMcneil = 20u;
constexpr u32 kSceneRooftopConfrontation = 21u;
constexpr f32 kMcneilAfterX = 32.0f;
constexpr f32 kMcneilAfterY = 22.0f;
constexpr f32 kCedarHouseAfterX = 83.0f;
constexpr f32 kCedarHouseAfterY = 35.0f;
constexpr f32 kBunyanAfterX = 79.0f;
constexpr f32 kBunyanAfterY = 26.0f;
constexpr f32 kCourtyardEntryX = 49.0f;
constexpr f32 kCourtyardEntryY = 75.0f;

void NoopCameraOffset(void*, i16, i16, bool) {}
void NoopSeedActor(void*, i32) {}
i16 ZeroCameraAngleY(void*) {
    return 0;
}
u8 ZeroFieldMode(void*) {
    return 0u;
}
i32 ZeroCameraTurn(void*, i32, i32) {
    return 0;
}
i32 LeadTileX(void* user) {
    return static_cast<DomainBridge*>(user)->lead_tile_x;
}
i32 LeadTileY(void* user) {
    return static_cast<DomainBridge*>(user)->lead_tile_y;
}
void NoopVoid(void*) {}
void NoopSetMode(void*, u8) {}
void NoopMemberFlag(void*, usize, u8) {}
void NoopSpawnTyped(void*, u8) {}
u16 BridgePadPressed(void* user) {
    return static_cast<DomainBridge*>(user)->pad_pressed;
}
u16 ZeroScriptPc(void*) {
    return 0u;
}
u8 ZeroByte(void*) {
    return 0u;
}

u32 SceneStepForActiveScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::mcneil_approach::McneilOps mcneil_ops{NoopCameraOffset, NoopSeedActor};
    const domain::scenario::manor_fights::GalleryOps gallery_ops{ZeroCameraAngleY};
    const domain::scenario::manor_infiltration::RoofOps roof_ops{ZeroFieldMode, ZeroCameraTurn};
    const domain::scenario::rooftop_confrontation::RooftopOps rooftop_ops{LeadTileX, LeadTileY, NoopVoid, NoopSetMode,
                                                                          ZeroCameraTurn};
    const domain::scenario::bunyan_raid::RaidOps raid_ops{
        ZeroByte,         NoopVoid,      NoopSpawnTyped, NoopMemberFlag, NoopMemberFlag,
        BridgePadPressed, NoopSeedActor, ZeroScriptPc,   ZeroByte,       ZeroByte};

    switch (state.scene) {
    case kSceneManorApproach:
        domain::scenario::manor_courtyard::StepManorApproach(host);
        break;
    case kSceneWallInfiltration:
        domain::scenario::manor_courtyard::StepWallInfiltration(host);
        break;
    case kSceneBoundaryWarning:
        domain::scenario::manor_courtyard::ShowBoundaryWarning(host);
        break;
    case kSceneCourtyardRetreat:
        domain::scenario::manor_infiltration::StepCourtyardRetreat(host);
        break;
    case kSceneGuardCapture:
        domain::scenario::manor_infiltration::StepGuardCapture(host);
        break;
    case kSceneManorFight:
        domain::scenario::manor_fights::StepManorFight(host);
        break;
    case kSceneGalleryFight:
        domain::scenario::manor_fights::StepGalleryFight(host, gallery_ops);
        break;
    case kSceneUpperFight:
        domain::scenario::manor_fights::StepUpperFight(host);
        break;
    case kSceneManorCutscene:
        domain::scenario::manor_infiltration::StepManorCutscene(host);
        break;
    case kSceneManorRoof:
        domain::scenario::manor_infiltration::StepManorRoof(host, roof_ops);
        break;
    case kSceneBunyanRaid:
        domain::scenario::bunyan_raid::StepBunyanRaid(host, raid_ops);
        break;
    case kSceneMcneil:
        domain::scenario::mcneil_approach::StepMcneil(host, mcneil_ops);
        break;
    case kSceneRooftopConfrontation:
        domain::scenario::rooftop_confrontation::StepRooftopConfrontation(host, rooftop_ops);
        break;
    default:
        return 0u;
    }
    bridge.Commit();
    return 1u;
}

ChapterBeat TriggerGuardOrBoss(ChapterState& state, ManorTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case ManorTrigger::GuardRocky:
        state.SetFlag(kManorFlagRockyCleared, &beat);
        ChapterState::StartBattle(EncounterId::Rocky, "guard_rocky", &beat);
        break;
    case ManorTrigger::GuardTorast:
        state.SetFlag(kManorFlagTorastCleared, &beat);
        ChapterState::StartBattle(EncounterId::Torast, "guard_torast", &beat);
        break;
    case ManorTrigger::GuardKassen:
        state.SetFlag(kManorFlagKassenCleared, &beat);
        ChapterState::StartBattle(EncounterId::Kassen, "guard_kassen", &beat);
        break;
    case ManorTrigger::GuardGigo:
        state.SetFlag(kManorFlagGigoCleared, &beat);
        state.SetFlag(kManorFlagGalleryCleared, &beat);
        ChapterState::StartBattle(EncounterId::Galtel, "guard_gigo_galtel", &beat);
        break;
    case ManorTrigger::GuardMegaera:
        state.SetFlag(kManorFlagMegaeraCleared, &beat);
        ChapterState::StartBattle(EncounterId::Doksen, "guard_megaera_doksen", &beat);
        break;
    case ManorTrigger::GuardAlarmPooch:
        state.SetFlag(kManorFlagAlarmCleared, &beat);
        ChapterState::StartBattle(EncounterId::Pooch, "guard_alarm_pooch", &beat);
        break;
    case ManorTrigger::AmalgamBoss:
        ChapterState::StartBattle(EncounterId::Amalgam, "amalgam", &beat);
        state.StartDialogue(kMsgAmalgamAfter, "amalgam_aftermath", &beat);
        state.SetFlag(kManorFlagAmalgamCleared, &beat);
        state.ChangeArea(AreaId::Mcneil, kMcneilAfterX, kMcneilAfterY, domain::scenario::kAreaEntryLoad, &beat);
        state.StartDialogue(kMsgMcneilAfter, "mcneil_zenny_aftermath", &beat);
        state.ChangeArea(AreaId::CedarWoodsHouse, kCedarHouseAfterX, kCedarHouseAfterY,
                         domain::scenario::kAreaEntryLoad, &beat);
        break;
    case ManorTrigger::BalioSunderCapture:
        state.SetFlag(kManorFlagBalioCapture, &beat);
        ChapterState::StartBattle(EncounterId::BalioSunderCapture, "balio_sunder_capture", &beat);
        state.SetFlag(kManorFlagBunyanStart, &beat);
        state.ChangeArea(AreaId::CedarWoodsBunyan, kBunyanAfterX, kBunyanAfterY, domain::scenario::kAreaEntryLoad,
                         &beat);
        break;
    default:
        return beat;
    }
    beat.handled = true;
    return beat;
}

ChapterBeat TriggerManorStoryBeat(ChapterState& state, ManorTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case ManorTrigger::ApproachGate:
        state.SetFlag(kManorFlagApproach, &beat);
        state.SetFlag(kManorFlagCourtyardOpen, &beat);
        state.SetFlag(kManorFlagGateCleared, &beat);
        state.ChangeArea(AreaId::McneilManorCourtyard, kCourtyardEntryX, kCourtyardEntryY,
                         domain::scenario::kAreaEntryLoad, &beat);
        break;
    case ManorTrigger::WallClimb:
        state.SetFlag(kManorFlagApproach, &beat);
        state.ChangeArea(AreaId::McneilManorCourtyard, kCourtyardEntryX, kCourtyardEntryY,
                         domain::scenario::kAreaEntryLoad, &beat);
        break;
    case ManorTrigger::PoulWallet:
        state.SetFlag(kManorFlagWalletReturned, &beat);
        state.StartDialogue(kMsgPoulWallet, "poul_wallet", &beat);
        break;
    case ManorTrigger::GhostHall:
        state.SetFlag(kManorFlagHallVisited, &beat);
        state.StartDialogue(kMsgGhostHall, "ghost_hall", &beat);
        break;
    case ManorTrigger::GhostVault:
        state.SetFlag(kManorFlagVaultVisited, &beat);
        state.StartDialogue(kMsgGhostVault, "ghost_vault", &beat);
        break;
    case ManorTrigger::RobinHoodZenny:
        if (!state.TestFlag(kManorFlagRobinHoodZenny)) {
            state.GrantZenny(kRobinHoodZennyReward, &beat);
            state.SetFlag(kManorFlagRobinHoodZenny, &beat);
        }
        break;
    case ManorTrigger::SeparateParty:
        state.LeaveMember(PartyMember::Rei, &beat);
        state.LeaveMember(PartyMember::Teepo, &beat);
        state.SplitParty(MemberBit(PartyMember::RyuYoung), &beat);
        state.leader_id = static_cast<u8>(PartyMember::RyuYoung);
        break;
    case ManorTrigger::BunyanRecovery:
        state.SetFlag(kManorFlagBunyanRecovered, &beat);
        state.SetFlag(kManorFlagBunyanComplete, &beat);
        beat.chapter_complete = true;
        break;
    default:
        return TriggerGuardOrBoss(state, trigger, beat);
    }
    beat.handled = true;
    return beat;
}

} // namespace

bool IsManorArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::Mcneil:
    case AreaId::CedarWoodsHouse:
    case AreaId::CedarWoodsBunyan:
    case AreaId::CedarWoodsHouseBalioSunder:
    case AreaId::Farm:
    case AreaId::McneilManorArea:
    case AreaId::MountGlaus:
    case AreaId::McneilManorCourtyard:
    case AreaId::McneilManor:
    case AreaId::McneilManorRoof:
        return true;
    default:
        return false;
    }
}

ChapterBeat TriggerManor(ChapterState& state, ManorTrigger trigger) {
    state.chapter = ChapterId::Manor;
    ChapterBeat beat{.chapter = ChapterId::Manor, .scene = state.scene, .sub_step = state.sub_step};
    return TriggerManorStoryBeat(state, trigger, beat);
}

ChapterBeat StepManor(ChapterState& state, const StepInput& input) {
    state.chapter = ChapterId::Manor;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerManor(state, static_cast<ManorTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::Manor, .scene = state.scene, .sub_step = state.sub_step};
    if (state.script_active) {
        DomainBridge bridge{};
        bridge.lead_tile_x = static_cast<i32>(input.position.x);
        bridge.lead_tile_y = static_cast<i32>(input.position.y);
        bridge.pad_pressed = input.pad_pressed;
        if (SceneStepForActiveScript(state, bridge, beat) != 0u) {
            beat.handled = true;
            return beat;
        }
    }

    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::Manor), state.area_id, input.phase,
                                                      input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
