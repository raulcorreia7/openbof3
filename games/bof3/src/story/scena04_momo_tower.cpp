#include "scena04_momo_tower.hpp"

#include <bof3/domain/scenario/momo_tower.hpp>

namespace bof3::story::childhood {
namespace {

constexpr u32 kScenePlantCamp = 10u;
constexpr u32 kSceneFactoryBoss = 11u;
constexpr u32 kMsgDumpValvesSealed = 11u;
constexpr u32 kMsgRocketLocked = 38u;
constexpr f32 kPlantEntryX = 68.0f;
constexpr f32 kPlantEntryY = 33.0f;
constexpr f32 kEygnockEntryX = 30.0f;
constexpr f32 kEygnockEntryY = 25.0f;
constexpr f32 kTowerMapCampX = 41.0f;
constexpr f32 kTowerMapCampY = 50.0f;
constexpr f32 kTowerFloorEntryX = 172.0f;
constexpr f32 kTowerFloorEntryY = 33.0f;
constexpr f32 kTowerMapLaunchX = 46.0f;
constexpr f32 kTowerMapLaunchY = 33.0f;
constexpr f32 kRocketLandingX = 14.0f;
constexpr f32 kRocketLandingY = 16.0f;

u8 BridgeTowerMember2FieldMode(void* user) {
    return static_cast<DomainBridge*>(user)->member2_field_mode;
}

void BridgeSpawnSlugActor(void* user, u8 slot) {
    auto* bridge = static_cast<DomainBridge*>(user);
    bridge->spawned_slot = slot;
    bridge->slug_spawned = true;
}

u32 RunActiveTowerDomainScript(ChapterState& state, DomainBridge& bridge, ChapterBeat& beat) {
    auto host = bridge.Bind(state, beat);
    const domain::scenario::momo_tower::FactoryOps factory_ops{BridgeTowerMember2FieldMode, BridgeSpawnSlugActor};
    switch (state.scene) {
    case kScenePlantCamp:
        domain::scenario::momo_tower::StepPlantCamp(host);
        break;
    case kSceneFactoryBoss:
        domain::scenario::momo_tower::StepFactoryBoss(host, factory_ops);
        break;
    default:
        return 0u;
    }
    bridge.Commit();
    return 1u;
}

void HandleDumpAndPlant(ChapterState& state, TowerTrapState& traps, TowerTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case TowerTrigger::DumpValveA:
        traps.valve_a_open = true;
        state.SetEventFlag(kDumpEventValveA, &beat);
        break;
    case TowerTrigger::DumpValveB:
        traps.valve_b_open = true;
        state.SetEventFlag(kDumpEventValveB, &beat);
        break;
    case TowerTrigger::DumpMutantBoss:
        if (!traps.DumpValvesOpen()) {
            state.StartDialogue(kMsgDumpValvesSealed, "dump_valves_sealed", &beat);
            beat.blocks_step = true;
            return;
        }
        ChapterState::StartBattle(EncounterId::Mutant, "dump_mutant", &beat);
        state.SetFlag(kDumpFlagMutantCleared, &beat);
        state.SetFlag(kDumpFlagGateCleared, &beat);
        state.ChangeArea(AreaId::Plant, kPlantEntryX, kPlantEntryY, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case TowerTrigger::PlantPeachBirth:
        state.JoinMember(PartyMember::Peco, &beat);
        state.SetFlag(kPlantFlagPecoBorn, &beat);
        state.SetFlag(kPlantFlagComplete, &beat);
        state.ChangeArea(AreaId::EygnockRoad, kEygnockEntryX, kEygnockEntryY, domain::scenario::kAreaEntryLoad, &beat);
        beat.chapter_complete = true;
        break;
    case TowerTrigger::PlantCampDeparture:
        state.SetFlag(kPlantFlagCampDone, &beat);
        state.ChangeArea(AreaId::MomoTowerWorldMap, kTowerMapCampX, kTowerMapCampY, domain::scenario::kFacingDownRight,
                         &beat);
        break;
    case TowerTrigger::FactoryBossRevisit:
        ChapterState::StartBattle(EncounterId::Shroom, "factory_shroom", &beat);
        break;
    default:
        break;
    }
}

} // namespace

bool IsTowerArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::MomoTowerFirstFloor:
    case AreaId::MomoTowerOutside:
    case AreaId::MomoTowerUpper:
    case AreaId::MomoTowerTop:
    case AreaId::RocketLanding:
    case AreaId::MomoTowerWorldMap:
    case AreaId::Plant:
    case AreaId::Dump:
        return true;
    default:
        return false;
    }
}

ChapterBeat TriggerTower(ChapterState& state, TowerTrapState& traps, TowerTrigger trigger) {
    state.chapter = ChapterId::MomoTower;
    ChapterBeat beat{.chapter = ChapterId::MomoTower, .scene = state.scene, .sub_step = state.sub_step};

    switch (trigger) {
    case TowerTrigger::IntroCutscene:
        state.SetFlag(kTowerFlagIntro, &beat);
        state.SetFlag(kTowerFlagOutsideSeen, &beat);
        state.ChangeArea(AreaId::MomoTowerFirstFloor, kTowerFloorEntryX, kTowerFloorEntryY,
                         domain::scenario::kAreaEntryLoad, &beat);
        break;
    case TowerTrigger::FlipTrapSwitch:
        traps.entry_plate_triggered = true;
        traps.switch_disarmed = true;
        state.SetFlag(kTowerFlagTrapTriggered, &beat);
        state.SetFlag(kTowerFlagTrapCleared, &beat);
        state.SetFlag(kTowerFlagFloorPassed, &beat);
        break;
    case TowerTrigger::UnlockRocketPad:
        traps.rocket_pad_unlocked = true;
        state.SetFlag(kTowerFlagTopReached, &beat);
        break;
    case TowerTrigger::LaunchRocket:
        if (!traps.RocketReady()) {
            state.StartDialogue(kMsgRocketLocked, "rocket_locked", &beat);
            beat.blocks_step = true;
            break;
        }
        state.SetFlag(kTowerFlagRocketLaunched, &beat);
        state.ChangeArea(AreaId::MomoTowerWorldMap, kTowerMapLaunchX, kTowerMapLaunchY, domain::scenario::kFacingUp,
                         &beat);
        state.SetFlag(kTowerFlagRocketLanded, &beat);
        state.ChangeArea(AreaId::RocketLanding, kRocketLandingX, kRocketLandingY, domain::scenario::kAreaEntryLoad,
                         &beat);
        break;
    case TowerTrigger::MomoJoins:
        state.JoinMember(PartyMember::Momo, &beat);
        break;
    case TowerTrigger::DumpValveA:
    case TowerTrigger::DumpValveB:
    case TowerTrigger::DumpMutantBoss:
    case TowerTrigger::PlantPeachBirth:
    case TowerTrigger::PlantCampDeparture:
    case TowerTrigger::FactoryBossRevisit:
        HandleDumpAndPlant(state, traps, trigger, beat);
        break;
    case TowerTrigger::None:
        return beat;
    }

    beat.handled = true;
    return beat;
}

ChapterBeat StepTower(ChapterState& state, TowerTrapState& traps, const StepInput& input) {
    state.chapter = ChapterId::MomoTower;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerTower(state, traps, static_cast<TowerTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::MomoTower, .scene = state.scene, .sub_step = state.sub_step};
    if (state.script_active) {
        DomainBridge bridge{};
        if (RunActiveTowerDomainScript(state, bridge, beat) != 0u) {
            beat.handled = true;
            return beat;
        }
    }

    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::MomoTower), state.area_id,
                                                      input.phase, input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
