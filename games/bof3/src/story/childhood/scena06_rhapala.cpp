#include "scena06_rhapala.hpp"

namespace bof3::story::childhood {
namespace {

constexpr i32 kDefaultNightPowerGain = 6;
constexpr i32 kDefaultNightDefenseGain = 5;
constexpr i32 kDefaultNightHpGain = 10;

void HandleBeydTrigger(ChapterState& state, BeydTrainingState& beyd, RhapalaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::BeydStartTraining:
        state.SetFlag(kRhapalaFlagBeydActive, &beat);
        state.ChangeArea(AreaId::BeydTraining, 14.0f, 60.0f, domain::scenario::kAreaEntryLoad, &beat);
        if (beyd.IsProperlyEquipped()) {
            state.SetFlag(kRhapalaFlagBeydGearReady, &beat);
        }
        break;
    case RhapalaTrigger::BeydTrainNight:
        beyd.TrainNight(kDefaultNightPowerGain, kDefaultNightDefenseGain, kDefaultNightHpGain);
        state.SetFlag(kRhapalaFlagBeydTrained, &beat);
        beat.Emit({.kind = ChapterActionKind::ApplyStats,
                   .id = static_cast<u32>(beyd.power),
                   .aux = static_cast<u32>(beyd.defense),
                   .x = static_cast<f32>(beyd.max_hp),
                   .label = "beyd_training_stats"});
        break;
    case RhapalaTrigger::BeydSparringFirst:
        state.StartBattle(EncounterId::BeydTraining1, "beyd_sparring_1", &beat);
        break;
    case RhapalaTrigger::BeydSparringSecond:
        state.StartBattle(EncounterId::BeydTraining2, "beyd_sparring_2", &beat);
        state.SetFlag(kRhapalaFlagBeydCleared, &beat);
        state.GrantZenny(kBeydTrainingRewardZenny, &beat);
        state.ChangeArea(AreaId::RhapalaWorldMap, 49.0f, 45.0f, domain::scenario::kFacingDownRight, &beat);
        break;
    case RhapalaTrigger::BeydZigDuel:
        state.SetFlag(kRhapalaFlagZigActive, &beat);
        state.StartBattle(EncounterId::BeydZigDuel, "beyd_zig_duel", &beat);
        state.SetFlag(kRhapalaFlagZigWon, &beat);
        state.SetFlag(kRhapalaFlagZigDone, &beat);
        break;
    default:
        break;
    }
}

void HandleLighthouseTrigger(ChapterState& state, LighthousePuzzle& lighthouse, RhapalaTrigger trigger,
                             ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::LighthousePickupChrysm:
        lighthouse.has_flame_chrysm = true;
        state.GrantItem(VitalItemId::FlameChrysm, &beat);
        state.SetFlag(kRhapalaFlagFlamePicked, &beat);
        break;
    case RhapalaTrigger::LighthouseInsertChrysm:
        if (!lighthouse.has_flame_chrysm) {
            state.StartDialogue(8u, "need_flame_chrysm", &beat);
            beat.blocks_step = true;
            return;
        }
        lighthouse.has_flame_chrysm = false;
        lighthouse.generator_powered = true;
        state.has_flame_chrysm = false;
        state.ClearFlag(kRhapalaFlagGeneratorArmed, &beat);
        state.SetFlag(kRhapalaFlagGeneratorPowered, &beat);
        state.SetFlag(kRhapalaFlagBeaconReady, &beat);
        state.SetEventFlag(kRhapalaEventGeneratorFuel, &beat);
        break;
    case RhapalaTrigger::LighthouseLightBeacon:
        if (!lighthouse.generator_powered) {
            state.StartDialogue(26u, "lighthouse_unpowered", &beat);
            beat.blocks_step = true;
            return;
        }
        lighthouse.beacon_left_lit = true;
        lighthouse.beacon_right_lit = true;
        state.SetEventFlag(kRhapalaEventBeaconLeft, &beat);
        state.SetEventFlag(kRhapalaEventBeaconRight, &beat);
        state.SetEventFlag(kRhapalaEventBeaconLit, &beat);
        break;
    case RhapalaTrigger::LighthouseGazerBoss:
        if (!lighthouse.BeaconReady()) {
            state.StartDialogue(27u, "beacon_not_lit", &beat);
            beat.blocks_step = true;
            return;
        }
        state.SetFlag(kRhapalaFlagLighthouseFloor1, &beat);
        state.SetFlag(kRhapalaFlagLighthouseFloor2, &beat);
        state.StartBattle(EncounterId::Gazer, "lighthouse_gazer", &beat);
        state.SetFlag(kRhapalaFlagGazerCleared, &beat);
        state.UnlockGene(GeneId::Radiance, &beat);
        break;
    default:
        break;
    }
}

void HandleZubloTrigger(ChapterState& state, ZubloLavaState& zublo, RhapalaTrigger trigger, ChapterBeat& beat) {
    switch (trigger) {
    case RhapalaTrigger::ZubloEnter:
        state.ChangeArea(AreaId::MountZubloEntrance, 16.0f, 32.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case RhapalaTrigger::ZubloStepLava: {
        const i32 damage = zublo.StepTile(true);
        beat.Emit({.kind = ChapterActionKind::ApplyStats,
                   .id = static_cast<u32>(damage),
                   .aux = zublo.lava_steps,
                   .label = "zublo_lava_damage"});
        break;
    }
    case RhapalaTrigger::ZubloVulcanBoss:
        state.StartBattle(EncounterId::Gisshan, "vulcan_gisshan", &beat);
        state.SetFlag(kZubloFlagVulcanCleared, &beat);
        state.ChangeArea(AreaId::UrkanTapaWorldMap, 53.0f, 35.0f, domain::scenario::kFacingRight, &beat);
        beat.chapter_complete = true;
        break;
    default:
        break;
    }
}

} // namespace

void BeydTrainingState::TrainNight(i32 power_gain, i32 defense_gain, i32 hp_gain) noexcept {
    const i32 gear_bonus = IsProperlyEquipped() ? 3 : 0;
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

    switch (trigger) {
    case RhapalaTrigger::SinkarGuildCheckpoint:
        state.ChangeArea(AreaId::RhapalaCheckpoint, 15.5f, 43.0f, domain::scenario::kAreaEntryLoad, &beat);
        state.ChangeArea(AreaId::CheckpointBridge, 47.0f, 83.0f, domain::scenario::kAreaEntryLoad, &beat);
        state.SetFlag(kRhapalaFlagCheckpointCleared, &beat);
        break;
    case RhapalaTrigger::DockArrival:
        state.SetFlag(kRhapalaFlagDockReached, &beat);
        state.SetFlag(kRhapalaFlagDockResolved, &beat);
        state.SetFlag(kRhapalaFlagShisuUnlocked, &beat);
        state.ChangeArea(AreaId::RhapalaDock, 51.0f, 33.0f, domain::scenario::kAreaEntryLoad, &beat);
        break;
    case RhapalaTrigger::BeydStartTraining:
    case RhapalaTrigger::BeydTrainNight:
    case RhapalaTrigger::BeydSparringFirst:
    case RhapalaTrigger::BeydSparringSecond:
    case RhapalaTrigger::BeydZigDuel:
        HandleBeydTrigger(state, progress.beyd, trigger, beat);
        break;
    case RhapalaTrigger::LighthousePickupChrysm:
    case RhapalaTrigger::LighthouseInsertChrysm:
    case RhapalaTrigger::LighthouseLightBeacon:
    case RhapalaTrigger::LighthouseGazerBoss:
        HandleLighthouseTrigger(state, progress.lighthouse, trigger, beat);
        break;
    case RhapalaTrigger::ZubloEnter:
    case RhapalaTrigger::ZubloStepLava:
    case RhapalaTrigger::ZubloVulcanBoss:
        HandleZubloTrigger(state, progress.zublo, trigger, beat);
        break;
    case RhapalaTrigger::None:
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
    const TriggerEffect effect = EvaluateTriggerPoint(static_cast<u32>(ChapterId::Rhapala), state.area_id,
                                                      input.phase, input.position, state.ToTriggerContext(input));
    ApplyTriggerEffect(state, effect, beat);
    return beat;
}

} // namespace bof3::story::childhood
