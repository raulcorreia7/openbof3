#include "scena06_rhapala.hpp"

namespace bof3::story::childhood {
namespace {

constexpr i32 kDefaultNightPowerGain = 6;
constexpr i32 kDefaultNightDefenseGain = 5;
constexpr i32 kDefaultNightHpGain = 10;
constexpr i32 kEquippedTrainingBonus = 3;
constexpr u32 kMsgNeedFlameChrysm = 8u;
constexpr u32 kMsgLighthouseUnpowered = 26u;
constexpr u32 kMsgBeaconNotLit = 27u;
constexpr f32 kBeydTrainingEntryX = 14.0f;
constexpr f32 kBeydTrainingEntryY = 60.0f;
constexpr f32 kRhapalaMapAfterBeydX = 49.0f;
constexpr f32 kRhapalaMapAfterBeydY = 45.0f;
constexpr f32 kZubloEntryX = 16.0f;
constexpr f32 kZubloEntryY = 32.0f;
constexpr f32 kUrkanMapEntryX = 53.0f;
constexpr f32 kUrkanMapEntryY = 35.0f;
constexpr f32 kCheckpointEntryX = 15.5f;
constexpr f32 kCheckpointEntryY = 43.0f;
constexpr f32 kCheckpointBridgeX = 47.0f;
constexpr f32 kCheckpointBridgeY = 83.0f;
constexpr f32 kRhapalaDockX = 51.0f;
constexpr f32 kRhapalaDockY = 33.0f;

bool TryHandleBeydTrigger(ChapterState& state, BeydTrainingState& beyd, RhapalaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::BeydStartTraining:
        state.SetFlag(kRhapalaFlagBeydActive, &beat);
        state.ChangeArea(AreaId::BeydTraining, kBeydTrainingEntryX, kBeydTrainingEntryY,
                         domain::scenario::kAreaEntryLoad, &beat);
        if (beyd.IsProperlyEquipped()) {
            state.SetFlag(kRhapalaFlagBeydGearReady, &beat);
        }
        return true;
    case RhapalaTrigger::BeydTrainNight:
        beyd.TrainNight(kDefaultNightPowerGain, kDefaultNightDefenseGain, kDefaultNightHpGain);
        state.SetFlag(kRhapalaFlagBeydTrained, &beat);
        beat.Emit({.kind = ChapterActionKind::ApplyStats,
                   .id = static_cast<u32>(beyd.power),
                   .aux = static_cast<u32>(beyd.defense),
                   .x = static_cast<f32>(beyd.max_hp),
                   .label = "beyd_training_stats"});
        return true;
    case RhapalaTrigger::BeydSparringFirst:
        ChapterState::StartBattle(EncounterId::BeydTraining1, "beyd_sparring_1", &beat);
        return true;
    case RhapalaTrigger::BeydSparringSecond:
        ChapterState::StartBattle(EncounterId::BeydTraining2, "beyd_sparring_2", &beat);
        state.SetFlag(kRhapalaFlagBeydCleared, &beat);
        state.GrantZenny(kBeydTrainingRewardZenny, &beat);
        state.ChangeArea(AreaId::RhapalaWorldMap, kRhapalaMapAfterBeydX, kRhapalaMapAfterBeydY,
                         domain::scenario::kFacingDownRight, &beat);
        return true;
    case RhapalaTrigger::BeydZigDuel:
        state.SetFlag(kRhapalaFlagZigActive, &beat);
        ChapterState::StartBattle(EncounterId::BeydZigDuel, "beyd_zig_duel", &beat);
        state.SetFlag(kRhapalaFlagZigWon, &beat);
        state.SetFlag(kRhapalaFlagZigDone, &beat);
        return true;
    default:
        return false;
    }
}

bool TryHandleLighthouseTrigger(ChapterState& state, LighthousePuzzle& lighthouse, RhapalaTrigger trigger,
                                ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::LighthousePickupChrysm:
        lighthouse.has_flame_chrysm = true;
        state.GrantItem(VitalItemId::FlameChrysm, &beat);
        state.SetFlag(kRhapalaFlagFlamePicked, &beat);
        return true;
    case RhapalaTrigger::LighthouseInsertChrysm:
        if (!lighthouse.has_flame_chrysm) {
            state.StartDialogue(kMsgNeedFlameChrysm, "need_flame_chrysm", &beat);
            beat.blocks_step = true;
            return true;
        }
        lighthouse.has_flame_chrysm = false;
        lighthouse.generator_powered = true;
        state.has_flame_chrysm = false;
        state.ClearFlag(kRhapalaFlagGeneratorArmed, &beat);
        state.SetFlag(kRhapalaFlagGeneratorPowered, &beat);
        state.SetFlag(kRhapalaFlagBeaconReady, &beat);
        state.SetEventFlag(kRhapalaEventGeneratorFuel, &beat);
        return true;
    case RhapalaTrigger::LighthouseLightBeacon:
        if (!lighthouse.generator_powered) {
            state.StartDialogue(kMsgLighthouseUnpowered, "lighthouse_unpowered", &beat);
            beat.blocks_step = true;
            return true;
        }
        lighthouse.beacon_left_lit = true;
        lighthouse.beacon_right_lit = true;
        state.SetEventFlag(kRhapalaEventBeaconLeft, &beat);
        state.SetEventFlag(kRhapalaEventBeaconRight, &beat);
        state.SetEventFlag(kRhapalaEventBeaconLit, &beat);
        return true;
    case RhapalaTrigger::LighthouseGazerBoss:
        if (!lighthouse.BeaconReady()) {
            state.StartDialogue(kMsgBeaconNotLit, "beacon_not_lit", &beat);
            beat.blocks_step = true;
            return true;
        }
        state.SetFlag(kRhapalaFlagLighthouseFloor1, &beat);
        state.SetFlag(kRhapalaFlagLighthouseFloor2, &beat);
        ChapterState::StartBattle(EncounterId::Gazer, "lighthouse_gazer", &beat);
        state.SetFlag(kRhapalaFlagGazerCleared, &beat);
        state.UnlockGene(GeneId::Radiance, &beat);
        return true;
    default:
        return false;
    }
}

bool TryHandleZubloTrigger(ChapterState& state, ZubloLavaState& zublo, RhapalaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::ZubloEnter:
        state.ChangeArea(AreaId::MountZubloEntrance, kZubloEntryX, kZubloEntryY, domain::scenario::kAreaEntryLoad,
                         &beat);
        return true;
    case RhapalaTrigger::ZubloStepLava: {
        const i32 damage = zublo.StepTile(true);
        beat.Emit({.kind = ChapterActionKind::ApplyStats,
                   .id = static_cast<u32>(damage),
                   .aux = zublo.lava_steps,
                   .label = "zublo_lava_damage"});
        return true;
    }
    case RhapalaTrigger::ZubloVulcanBoss:
        ChapterState::StartBattle(EncounterId::Gisshan, "vulcan_gisshan", &beat);
        state.SetFlag(kZubloFlagVulcanCleared, &beat);
        state.ChangeArea(AreaId::UrkanTapaWorldMap, kUrkanMapEntryX, kUrkanMapEntryY, domain::scenario::kFacingRight,
                         &beat);
        beat.chapter_complete = true;
        return true;
    default:
        return false;
    }
}

} // namespace

void BeydTrainingState::TrainNight(i32 power_gain, i32 defense_gain, i32 hp_gain) noexcept {
    const i32 gear_bonus = IsProperlyEquipped() ? kEquippedTrainingBonus : 0;
    power += power_gain + gear_bonus;
    defense += defense_gain + gear_bonus;
    max_hp += hp_gain;
    hp = max_hp;
    ++nights_trained;
}

i32 ZubloLavaState::StepTile(bool is_lava) noexcept {
    if (!is_lava) return 0;
    ++lava_steps;
    const i32 damage = heat_ward_active ? 0 : kZubloLavaStepDamage;
    heat_damage_taken += damage;
    return damage;
}

bool IsRhapalaArea(u32 area_id) noexcept {
    switch (static_cast<AreaId>(area_id)) {
    case AreaId::RhapalaCheckpoint:
    case AreaId::WyndiaHoneyBalcony:
    case AreaId::RhapalaEntrance:
    case AreaId::CheckpointBridge:
    case AreaId::RhapalaBattlefield:
    case AreaId::LighthouseOutside:
    case AreaId::LighthouseInside:
    case AreaId::RhapalaWorldMap:
    case AreaId::BeydTraining:
    case AreaId::RhapalaHut:
    case AreaId::RhapalaDock:
    case AreaId::MountZubloEntrance:
    case AreaId::MountZubloEarly:
    case AreaId::MountZubloGisshan:
        return true;
    default:
        return false;
    }
}

ChapterBeat TriggerRhapala(ChapterState& state, RhapalaProgress& progress, RhapalaTrigger trigger) {
    state.chapter = ChapterId::Rhapala;
    ChapterBeat beat{.chapter = ChapterId::Rhapala, .scene = state.scene, .sub_step = state.sub_step};

    if (TryHandleBeydTrigger(state, progress.beyd, trigger, beat) ||
        TryHandleLighthouseTrigger(state, progress.lighthouse, trigger, beat) ||
        TryHandleZubloTrigger(state, progress.zublo, trigger, beat)) {
        beat.handled = true;
        return beat;
    }

    switch (trigger) {
    case RhapalaTrigger::SinkarGuildCheckpoint:
        state.ChangeArea(AreaId::RhapalaCheckpoint, kCheckpointEntryX, kCheckpointEntryY,
                         domain::scenario::kAreaEntryLoad, &beat);
        state.ChangeArea(AreaId::CheckpointBridge, kCheckpointBridgeX, kCheckpointBridgeY,
                         domain::scenario::kAreaEntryLoad, &beat);
        state.SetFlag(kRhapalaFlagCheckpointCleared, &beat);
        break;
    case RhapalaTrigger::DockArrival:
        state.SetFlag(kRhapalaFlagDockReached, &beat);
        state.SetFlag(kRhapalaFlagDockResolved, &beat);
        state.SetFlag(kRhapalaFlagShisuUnlocked, &beat);
        state.ChangeArea(AreaId::RhapalaDock, kRhapalaDockX, kRhapalaDockY, domain::scenario::kAreaEntryLoad, &beat);
        break;
    default:
        return beat;
    }

    beat.handled = true;
    return beat;
}

ChapterBeat StepRhapala(ChapterState& state, RhapalaProgress& progress, const StepInput& input) {
    state.chapter = ChapterId::Rhapala;
    if (input.area_id != 0u) state.area_id = input.area_id;
    if (input.trigger_id != 0u) {
        return TriggerRhapala(state, progress, static_cast<RhapalaTrigger>(input.trigger_id));
    }

    ChapterBeat beat{.chapter = ChapterId::Rhapala, .scene = state.scene, .sub_step = state.sub_step};
    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::Rhapala), state.area_id, input.phase,
                                                      input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
