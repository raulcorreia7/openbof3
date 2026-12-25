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

constexpr u32 kEventFlagRaidChest = 4u;
constexpr u32 kSeVoice23Init = 23u;

DomainBridge* AsManorBridge(void* user) noexcept {
    return static_cast<DomainBridge*>(user);
}

void BridgeStepCameraOffsetZ(void* user, i16 delta, i16 reset_value, bool reset) {
    auto* bridge = AsManorBridge(user);
    bridge->camera_offset_z = reset ? reset_value : static_cast<i16>(bridge->camera_offset_z + delta);
}

void BridgeSeedLeadActor(void* user, i32 script_id) {
    auto* bridge = AsManorBridge(user);
    bridge->lead_script_id = script_id;
    bridge->member0_script_pc = 0u;
}

i16 BridgeCameraAngleY(void* user) {
    return AsManorBridge(user)->camera_angle_y;
}

u8 BridgeFieldMode(void* user) {
    return AsManorBridge(user)->field_mode;
}

i32 BridgeCameraTurnX(void* user, i32 target, i32 step) {
    auto* bridge = AsManorBridge(user);
    const i32 current = bridge->camera_angle_x;
    if (current == target || step == 0) {
        return 0;
    }
    const i32 next = current + step;
    if ((step > 0 && next >= target) || (step < 0 && next <= target)) {
        bridge->camera_angle_x = static_cast<i16>(target);
        return 0;
    }
    bridge->camera_angle_x = static_cast<i16>(next);
    return target - next;
}

i32 LeadTileX(void* user) {
    return AsManorBridge(user)->lead_tile_x;
}

i32 LeadTileY(void* user) {
    return AsManorBridge(user)->lead_tile_y;
}

void BridgeInitVoice23(void* user) {
    auto* bridge = AsManorBridge(user);
    bridge->voice23_active = true;
    bridge->beat->Emit({.kind = ChapterActionKind::PlaySe, .id = kSeVoice23Init, .label = "voice23"});
}

void BridgeSetSceneMode(void* user, u8 mode) {
    AsManorBridge(user)->scene_mode = mode;
}

void BridgeClearReiJoined(void* user) {
    auto* bridge = AsManorBridge(user);
    bridge->state->LeaveMember(PartyMember::Rei, bridge->beat);
}

void BridgeSetMemberFlag(void* user, usize member, u8 mask) {
    auto* bridge = AsManorBridge(user);
    if (member < bridge->member_flags.size()) {
        bridge->member_flags[member] = static_cast<u8>(bridge->member_flags[member] | mask);
    }
}

void BridgeClearMemberFlag(void* user, usize member, u8 mask) {
    auto* bridge = AsManorBridge(user);
    if (member < bridge->member_flags.size()) {
        bridge->member_flags[member] = static_cast<u8>(bridge->member_flags[member] & static_cast<u8>(~mask));
    }
}

void BridgeSpawnTyped(void* user, u8 type) {
    auto* bridge = AsManorBridge(user);
    bridge->last_spawned_type = type;
    ++bridge->spawned_slot;
}

u8 BridgeChestFlag4(void* user) {
    return AsManorBridge(user)->state->TestEventFlag(kEventFlagRaidChest) ? 1u : 0u;
}

u16 BridgePadPressed(void* user) {
    return AsManorBridge(user)->pad_pressed;
}

u16 BridgeMember0ScriptPc(void* user) {
    return AsManorBridge(user)->member0_script_pc;
}

u8 BridgeMember0AnimDelay(void* user) {
    return AsManorBridge(user)->member0_anim_delay;
}

u8 BridgeCameraMoving(void* user) {
    return AsManorBridge(user)->camera_moving ? 1u : 0u;
}

u32 SceneStepForActiveScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::mcneil_approach::McneilOps mcneil_ops{BridgeStepCameraOffsetZ, BridgeSeedLeadActor};
    const domain::scenario::manor_fights::GalleryOps gallery_ops{BridgeCameraAngleY};
    const domain::scenario::manor_infiltration::RoofOps roof_ops{BridgeFieldMode, BridgeCameraTurnX};
    const domain::scenario::rooftop_confrontation::RooftopOps rooftop_ops{LeadTileX, LeadTileY, BridgeInitVoice23,
                                                                          BridgeSetSceneMode, BridgeCameraTurnX};
    const domain::scenario::bunyan_raid::RaidOps raid_ops{
        BridgeChestFlag4, BridgeClearReiJoined, BridgeSpawnTyped,      BridgeSetMemberFlag,    BridgeClearMemberFlag,
        BridgePadPressed, BridgeSeedLeadActor,  BridgeMember0ScriptPc, BridgeMember0AnimDelay, BridgeCameraMoving};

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
