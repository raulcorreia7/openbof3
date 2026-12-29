// [bof3:boss.shared] Shared boss encounter lifecycle runner, Childhood/Early boss state machines
// (BOSS001..BOSS028), and prologue Gary & Mogu compatibility controller.
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss028/16/, src/overlays/boss/shared/
#include "bosses_internal.hpp"

#include <algorithm>
#include <array>

namespace bof3::story::boss {
namespace {

constexpr f64 kRetreatHpThreshold = 0.25;
constexpr i32 kDefaultPartMaxHp = 1000;
constexpr usize kGaryMoguScriptCount = kGaryMogu.gary_charred_scripts.size();
constexpr usize kStepTable4 = 4u;
constexpr u32 kBossIdContestGarr = 22u;

// Shared battle result and dialogue/script constants.
constexpr u8 kResultCharredBit = 4u;
constexpr u8 kResultVictoryOrRetreatMask = 0x06u;
constexpr u8 kScriptStepSample = 5u;
constexpr u16 kEnemySeBase = 0x0600u;
constexpr u16 kEnemySeOne = 0x0601u;
constexpr u16 kEnemySeTwo = 0x0602u;
constexpr u16 kEnemySeThree = 0x0603u;
constexpr u16 kTargetEnemySide = 0x80u;

// BOSS001 / BOSS004 / BOSS007 prologue constants.
constexpr u8 kCharCollapseScript = 4u;
constexpr u16 kMineCrewTimerFrames = 60u;
constexpr u8 kMineCrewDefeatSubStep = 0x32u;
constexpr u8 kMineCrewDefeatOrder = 8u;
constexpr u8 kOperatorDefeatOrder = 6u;
constexpr u8 kOperatorVictoryOrder = 2u;
constexpr u8 kOperatorVictoryBgm = 4u;
constexpr u8 kOperatorDefeatSubStep = 50u;
constexpr u8 kOperatorRyuBreathScript = 0x2Cu;
constexpr u16 kOperatorTurnDelay = 0x3Cu;

// BOSS002 Nue constants.
constexpr u16 kNueDialogueFlee = 25u;
constexpr u8 kNueFleeScript = 6u;
constexpr u8 kNueMtGlausVar0 = 0x24u;
constexpr u8 kNueMtGlausBgm = 0x1Bu;
constexpr u8 kNueCaveVar0 = 0x6Du;
constexpr u8 kNueCaveBgm = 0x18u;

// BOSS008 Arena Challengers dissolve constants.
constexpr u16 kDissolveStartTimer = 0x40u;
constexpr u8 kDissolveRingStep = 4u;
constexpr u8 kDissolveRingMax = 0x30u;
constexpr u16 kDissolveRecord = 0x83u;
constexpr std::array<u8, kStepTable4> kChallengerVictoryVar0{0x11u, 0x20u, 0x30u, 0x44u};
constexpr std::array<i32, kStepTable4> kChallengerFadeR{0xBF, 0xFF, 0xFF, 0xFF};
constexpr std::array<i32, kStepTable4> kChallengerFadeG{0xFF, 0xBF, 0xBF, 0xFF};
constexpr std::array<i32, kStepTable4> kChallengerFadeB{0xBF, 0xFF, 0xBF, 0xBF};

// BOSS012 Amalgam wipe constants.
constexpr u8 kAmalgamWipeStep = 2u;
constexpr u8 kAmalgamWipeMax = 0x56u;
constexpr u8 kAmalgamVictoryVar0 = 0x23u;
constexpr i32 kAmalgamPaletteR = 0x80;
constexpr i32 kAmalgamPaletteG = 0xA0;
constexpr i32 kAmalgamPaletteB = 0xE0;

// BOSS013 Balio & Sunder I/II + Captive Nina constants.
constexpr u16 kBalioSceneRecord = 0xEEu;
constexpr u16 kSunderSceneRecord = 0xEFu;
constexpr u16 kNinaSceneRecord = 0xF9u;
constexpr u16 kBalioDialogueSunderFreed = 37u;
constexpr u16 kBalioDialogueBalioFreed = 38u;
constexpr u16 kBalioDialogueBlockAttack = 39u;
constexpr u16 kBalioDialogueSunderLow = 40u;
constexpr u16 kBalioDialogueBalioRetreat = 41u;
constexpr u16 kBalioDialogueSunderRetreat = 42u;
constexpr u8 kBalioCaptureVar0 = 0x32u;
constexpr u8 kBalioRescueWinVar0 = 0x14u;
constexpr u8 kBalioRescueLossVar0 = 0x50u;
constexpr u8 kBalioRescueBgm = 0x31u;
constexpr u8 kBalioCaptureOrder = 3u;
constexpr u8 kNinaRevealedScript = 4u;
constexpr u8 kNinaFleeScript = 2u;
constexpr i32 kNinaFleeStepX = 0x8000;
constexpr i32 kNinaFleeExitX = 0x40000;

// BOSS014 / BOSS015 / BOSS017 constants.
constexpr u8 kRockyVictoryVar0 = 0x0Cu;
constexpr u8 kPoochVictoryVar0 = 0x4Bu;
constexpr u8 kMutantVictoryVar0 = 0x14u;

// BOSS018 Contest Dodai constants.
constexpr u8 kContestEntranceScript = 2u;
constexpr u8 kDodaiIntactScript = 2u;
constexpr u8 kDodaiDamagedScript = 3u;
constexpr u8 kDodaiCollapsedScript = 4u;
constexpr u16 kContestDodgeFrom = 4u;
constexpr u16 kContestDodgeTo = 5u;
constexpr f64 kDodaiLowHpRatio = 0.25;
constexpr u8 kContestDodaiWinSubStep = 0x1Au;
constexpr u8 kContestSwitchSubStep = 0x1Cu;
constexpr u8 kContestHeroOrderBase = 0x2Cu;
constexpr std::array<u8, kStepTable4> kContestVictorySubSteps{0x1Bu, 0x23u, 0x29u, 0x1Bu};

// BOSS021 / BOSS022 / BOSS023 / BOSS024 constants.
constexpr u16 kAllSlotsSilenceMask = 0x01FFu;
constexpr u8 kEmitaiDefeatScript = 4u;
constexpr u8 kEmitaiVictoryVar0 = 0x0Au;
constexpr u16 kContestGarrEntranceRecord = 0x153u;
constexpr u16 kContestGarrRestoreRecord = 0xAAu;
constexpr u8 kContestGarrRestoreScript = 6u;
constexpr u8 kContestGarrVar0 = 0x0Cu;
constexpr u8 kContestGarrPartyOrder = 3u;
constexpr u8 kContestGarrBgm = 0x6Au;
constexpr u8 kBullyVictoryVar0 = 0x0Au;
constexpr f64 kStallionRegenRatio = 0.45;
constexpr i32 kStallionRegenPct = 15;
constexpr i32 kPctDivisor = 100;
constexpr u8 kStallionVictoryVar0 = 5u;
constexpr u8 kStallionVictoryBgm = 0x44u;

// BOSS025 Beyd Training & Zig Duel constants.
constexpr u8 kTraining1SubStep = 4u;
constexpr u8 kTraining2Var0 = 4u;
constexpr u8 kTraining2MaxRound = 21u;
constexpr u8 kTraining1TurnCount = 7u;
constexpr u16 kTraining1DialogueBase = 25u;
constexpr u16 kTraining1DefeatDialogue = 32u;
constexpr u16 kTraining1ForcedAbility = 0x46u;
constexpr u8 kTraining1AbilityTurn = 4u;
constexpr u8 kTraining1FinishTurn = 6u;
constexpr u8 kZigTauntScript = 0x0Cu;
constexpr u8 kZigDeathScript = 0x0Du;
constexpr u8 kBeydDeathScript = 0x0Fu;
constexpr u8 kZigDuelBeydKoSubStep = 0x0Fu;
constexpr u8 kZigDuelZigKoSubStep = 7u;
constexpr u8 kZigDuelInterfereSubStep = 0x14u;
constexpr u16 kZigDuelTargetBeyd = 3u;
constexpr u16 kZigDuelTargetZig = 4u;

// BOSS028 Garr Arena Drop Attack constants.
constexpr u16 kGarrArenaRecord = 0x15Cu;
constexpr u8 kGarrDropScript = 4u;
constexpr u8 kGarrShadowScript = 6u;
constexpr u8 kGarrDropBounceCount = 6u;
constexpr i32 kGarrDropStartZ = 0x1000;
constexpr i32 kGarrDropFloorZ = 0x200;
constexpr i32 kGarrDropBounceZ = 0x400;
constexpr i32 kGarrDropInitAccel = -0x20;
constexpr i32 kGarrDropBounceAccel = 0x40;
constexpr u8 kGarrArenaVictoryVar0 = 30u;

// Shared standard phase cadence table (stance -> strike -> signature -> desperation).
void StepStandardStance(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 0u;
}
void StepStandardPress(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 1u;
    ctx.last_sound_id = kEnemySeBase;
}
void StepStandardSignature(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 2u;
    ctx.last_sound_id = kEnemySeOne;
    ctx.allow_signature = true;
}
void StepStandardEnrage(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = kDodaiDamagedScript;
    ctx.last_sound_id = kEnemySeTwo;
    ctx.allow_signature = true;
    ctx.escalate_aoe = true;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kStandardPhaseSteps{{
    StepStandardStance,
    StepStandardPress,
    StepStandardSignature,
    StepStandardEnrage,
}};

void ApplyStandardPhaseScript(const BossEncounter& program, BossState& ctx) {
    const usize idx = std::min<usize>(ctx.phase_tier > 0u ? static_cast<usize>(ctx.phase_tier - 1u) : 0u,
                                      kStandardPhaseSteps.size() - 1u);
    (void)bof3::DispatchByteFrom(kStandardPhaseSteps, 0u, idx, program, ctx);
}

void ApplyCharredActorState(GaryMoguActorState& actor, i32 sampled_height,
                            const std::array<u8, kGaryMoguScriptCount>& charred_scripts, u8 script_id) noexcept {
    actor.pos_y_fixed += kGaryMogu.coord_half;
    actor.pos_z_int = sampled_height;
    actor.scene_record = kGaryMogu.charred_scene_record;
    actor.active_scripts = charred_scripts;
    actor.mirror = false;
    actor.script_id = script_id;
    actor.charred = true;
    actor.collapse_step = 2u;
}

// --- BOSS001 Gary & Mogu collapse steps ---
void StepGaryMoguCollapseStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_timer = kGaryMogu.mogu_char_timer;
    for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
        ctx.parts[i].script_id = kCharCollapseScript;
    }
    if (ctx.prim_emitter != nullptr) {
        ctx.prim_emitter->CellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette, kGaryMogu.charred_palette);
    }
    ctx.defeat_sub_step = 1u;
}

void StepGaryMoguCollapseDrop(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer > 0u) --ctx.work_timer;
    if (ctx.work_timer == 0u) {
        for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
            ctx.parts[i].scene_record = kGaryMogu.charred_scene_record;
            ctx.parts[i].mirror = false;
            ctx.parts[i].script_id = i == 0u ? 1u : 0u;
        }
        ctx.battle_result |= kGaryMogu.battle_result_charred_bit;
        ctx.SetFlag(BossFlag::CollapseComplete);
        if (ctx.prim_emitter != nullptr) {
            ctx.prim_emitter->CellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette,
                                             kGaryMogu.charred_palette);
        }
        ctx.defeat_sub_step = 2u;
    }
}

void StepGaryMoguCollapseLoop(const BossEncounter& /*program*/, BossState& /*ctx*/) {}

constexpr std::array<detail::BossStepFn, kStepTable4> kGaryMoguCollapseSteps{{
    StepGaryMoguCollapseStart,
    StepGaryMoguCollapseDrop,
    StepGaryMoguCollapseLoop,
    nullptr,
}};

// --- BOSS004 Mine Crew collapse steps ---
void StepMineCrewCollapseStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_timer = kMineCrewTimerFrames;
    for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
        ctx.parts[i].script_id = kCharCollapseScript;
    }
    ctx.defeat_sub_step = 1u;
}

void StepMineCrewCollapseDrop(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer > 0u) --ctx.work_timer;
    if (ctx.work_timer == 0u) {
        const bool mirror = ctx.encounter_variant != 1u;
        for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
            ctx.parts[i].scene_record = kGaryMogu.charred_scene_record;
            ctx.parts[i].mirror = mirror;
            ctx.parts[i].script_id = 1u;
        }
        ctx.battle_result |= kResultCharredBit;
        ctx.SetFlag(BossFlag::CollapseComplete);
        ctx.defeat_sub_step = 2u;
    }
}

constexpr std::array<detail::BossStepFn, kStepTable4> kMineCrewCollapseSteps{{
    StepMineCrewCollapseStart,
    StepMineCrewCollapseDrop,
    StepGaryMoguCollapseLoop,
    nullptr,
}};

// --- BOSS008 Arena Challengers dissolve steps ---
void StepChallengerDissolveStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_timer = kDissolveStartTimer;
    ctx.flash_threshold = kDissolveStartTimer;
    ctx.ring_radius = 0u;
    ctx.last_sound_id = kEnemySeOne;
    ctx.SetFlag(BossFlag::DissolveActive);
    ctx.defeat_sub_step = 1u;
}

void StepChallengerDissolveFlash(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer == ctx.flash_threshold) {
        const usize v = static_cast<usize>(ctx.encounter_variant) % kStepTable4;
        if (ctx.prim_emitter != nullptr) {
            (void)ctx.prim_emitter->AllocPaletteFade(ctx.boss_id, kChallengerFadeR[v], kChallengerFadeG[v],
                                                     kChallengerFadeB[v], 1u);
        }
        ctx.flash_threshold = static_cast<u16>(ctx.flash_threshold >> 1u);
    } else if (ctx.work_timer > 0u) {
        --ctx.work_timer;
    }
    if (ctx.work_timer == 0u) ctx.defeat_sub_step = 2u;
}

void StepChallengerDissolveExpand(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.prim_emitter != nullptr) detail::EmitGlowRing(ctx, ctx.encounter_variant, *ctx.prim_emitter);
    if (ctx.ring_radius >= kDissolveRingMax) {
        ctx.last_sound_id = kEnemySeTwo;
        ctx.defeat_sub_step = kDodaiDamagedScript;
    } else {
        ctx.ring_radius = static_cast<u8>(ctx.ring_radius + kDissolveRingStep);
    }
}

void StepChallengerDissolveShrink(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.prim_emitter != nullptr) detail::EmitGlowRing(ctx, ctx.encounter_variant, *ctx.prim_emitter);
    if (ctx.ring_radius <= kDissolveRingStep) {
        ctx.ring_radius = 0u;
        ctx.parts[0].scene_record = kDissolveRecord;
        ctx.parts[0].script_id = 0u;
        ctx.parts[0].mirror = ctx.encounter_variant == 1u || ctx.encounter_variant == 2u;
        ctx.ClearFlag(BossFlag::DissolveActive);
        if (ctx.prim_emitter != nullptr) ctx.prim_emitter->FreePaletteFadeByOwner(ctx.boss_id);
        return;
    }
    ctx.ring_radius = static_cast<u8>(ctx.ring_radius - kDissolveRingStep);
}

constexpr std::array<detail::BossStepFn, kStepTable4> kChallengerDissolveSteps{{
    StepChallengerDissolveStart,
    StepChallengerDissolveFlash,
    StepChallengerDissolveExpand,
    StepChallengerDissolveShrink,
}};

// --- BOSS012 Amalgam death wipe steps ---
void StepAmalgamDeathWait(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.SetFlag(BossFlag::AmalgamWipeActive);
    ctx.defeat_sub_step = 1u;
}

void StepAmalgamDeathStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.wipe_progress = 0u;
    ctx.last_sound_id = kEnemySeOne;
    if (ctx.prim_emitter != nullptr) detail::EmitAmalgamWipe(ctx, *ctx.prim_emitter);
    ctx.defeat_sub_step = 2u;
}

void StepAmalgamDeathWipe(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.prim_emitter != nullptr) detail::EmitAmalgamWipe(ctx, *ctx.prim_emitter);
    ctx.wipe_progress = static_cast<u8>(std::min<u32>(kAmalgamWipeMax, ctx.wipe_progress + kAmalgamWipeStep));
    if (ctx.wipe_progress >= kAmalgamWipeMax) ctx.defeat_sub_step = kDodaiDamagedScript;
}

void StepAmalgamDeathEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.ClearFlag(BossFlag::AmalgamWipeActive);
    ctx.palette_anim_active = false;
    if (ctx.prim_emitter != nullptr) ctx.prim_emitter->FreePaletteFadeByOwner(ctx.boss_id);
}

constexpr std::array<detail::BossStepFn, kStepTable4> kAmalgamDeathSteps{{
    StepAmalgamDeathWait,
    StepAmalgamDeathStart,
    StepAmalgamDeathWipe,
    StepAmalgamDeathEnd,
}};

// --- BOSS013 Captive Nina flee steps ---
void StepNinaFleeStart(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.part_count > 2u) {
        ctx.parts[2].scene_record = kNinaSceneRecord;
        ctx.parts[2].script_id = kNinaFleeScript;
    }
    ctx.sub_step = 1u;
}

void StepNinaFleeMove(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x += kNinaFleeStepX;
    if (ctx.effect_pos_x >= kNinaFleeExitX) ctx.sub_step = 2u;
}

void StepNinaFleeDone(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.part_count > 2u) ctx.parts[2].alive = false;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kNinaFleeSteps{{
    StepNinaFleeStart,
    StepNinaFleeMove,
    StepNinaFleeDone,
    nullptr,
}};

// --- Shared Entrance -> Stance steps (BOSS018 / BOSS022) ---
void StepEntrancePlay(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = ctx.boss_id == kBossIdContestGarr ? 0u : kContestEntranceScript;
    ctx.mode_step = 1u;
}

void StepEntranceComplete(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.SetFlag(BossFlag::EntranceDone);
    if (ctx.boss_id == kBossIdContestGarr) ctx.parts[0].scene_record = kContestGarrRestoreRecord;
    ctx.mode_step = 2u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kEntranceSteps{{
    StepEntrancePlay,
    StepEntranceComplete,
    StepStandardPress,
    nullptr,
}};

// --- BOSS025 Beyd Training 1 7-turn scripted sequence ---
void StepTraining1Turn(const BossEncounter& /*program*/, BossState& ctx) {
    const u8 turn = std::min<u8>(ctx.turn_cursor, static_cast<u8>(kTraining1TurnCount - 1u));
    ctx.active_dialogue_id = static_cast<u16>(kTraining1DialogueBase + turn);
    ctx.round = static_cast<u8>((turn >> 1u) + 1u);
    if (turn == kTraining1AbilityTurn) {
        ctx.forced_ability = true;
        ctx.forced_ability_id = kTraining1ForcedAbility;
    } else if (turn == kTraining1FinishTurn) {
        ctx.parts[0].hp = 1;
        ctx.forced_ability = false;
    }
}

// --- BOSS028 Garr Arena 4-step airborne drop & bounce physics ---
void StepGarrDropInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z = kGarrDropStartZ;
    ctx.effect_vel_z = 0;
    ctx.effect_accel_z = kGarrDropInitAccel;
    ctx.bounce_count = kGarrDropBounceCount;
    ctx.parts[0].scene_record = kGarrArenaRecord;
    ctx.parts[0].script_id = kGarrDropScript;
    if (ctx.part_count > 1u) {
        ctx.parts[1].alive = true;
        ctx.parts[1].script_id = kGarrShadowScript;
    }
    ctx.SetFlag(BossFlag::DropActive);
    ctx.sub_step = 1u;
}

void StepGarrDropFall(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z += ctx.effect_vel_z;
    ctx.effect_vel_z += ctx.effect_accel_z;
    if (ctx.effect_pos_z < kGarrDropFloorZ) {
        ctx.effect_pos_z = kGarrDropFloorZ;
        ctx.effect_vel_z = 0;
        ctx.effect_accel_z = kGarrDropBounceAccel;
        ctx.last_sound_id = kEnemySeBase;
        if (ctx.bounce_count > 0u) {
            --ctx.bounce_count;
            ctx.sub_step = 2u;
        } else {
            ctx.sub_step = kDodaiDamagedScript;
        }
    }
}

void StepGarrDropBounce(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z += ctx.effect_vel_z;
    ctx.effect_vel_z += ctx.effect_accel_z;
    if (ctx.effect_pos_z > kGarrDropBounceZ) {
        ctx.effect_pos_z = kGarrDropBounceZ;
        ctx.effect_vel_z = 0;
        ctx.effect_accel_z = -kGarrDropBounceAccel;
        ctx.sub_step = 1u;
    }
}

void StepGarrDropRise(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z += ctx.effect_vel_z;
    ctx.effect_vel_z += ctx.effect_accel_z;
    if (ctx.effect_pos_z > kGarrDropStartZ) {
        ctx.target_selector = kTargetEnemySide;
        ctx.ClearFlag(BossFlag::DropActive);
        ctx.sub_step = 0u;
    }
}

constexpr std::array<detail::BossStepFn, kStepTable4> kGarrDropSteps{{
    StepGarrDropInit,
    StepGarrDropFall,
    StepGarrDropBounce,
    StepGarrDropRise,
}};

// Shared prologue Whelp Breath reprisal event handler (BOSS001 & BOSS004).
void HandlePrologueWhelpEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                              u16 ability_id, bool set_charred_cells) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    switch (evt) {
    case BossEvent::BattleReset:
        ctx.ryu_dragon_form = true;
        break;
    case BossEvent::RestartBegin:
        if (ctx.reprisal_pending && ctx.target_selector == 0u) ctx.SetFlag(BossFlag::ReprisalArmed);
        break;
    case BossEvent::RestartEnd:
        if (ctx.HasFlag(BossFlag::ReprisalArmed)) {
            ctx.forced_ability = true;
            ctx.forced_ability_id = kGaryMogu.whelp_breath_ability;
            ctx.target_selector = kTargetEnemySide;
        }
        break;
    case BossEvent::ActionStart:
        if (active_battler == 0u && ability_id == kGaryMogu.whelp_breath_ability) {
            for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
                ctx.parts[i].hp = 1;
                ctx.parts[i].max_hp = 1;
            }
            ctx.ryu_dragon_form = false;
            ctx.SetFlag(BossFlag::GaryMoguCharred);
            if (set_charred_cells && ctx.prim_emitter != nullptr) {
                ctx.prim_emitter->CellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette,
                                                 kGaryMogu.charred_palette);
                ctx.prim_emitter->CellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette,
                                                 kGaryMogu.charred_palette);
            }
        }
        break;
    case BossEvent::TurnEnd:
    case BossEvent::Tick:
    case BossEvent::EffectsLoaded:
        break;
    }
}

void SyncContestDodaiState(BossState& ctx) noexcept {
    if (ctx.part_count < kDodaiDamagedScript) return;
    auto update_dodai = [](BossPartState& part, u8& tile_state) {
        if (part.hp <= 0) {
            part.alive = false;
            part.script_id = kDodaiCollapsedScript;
            tile_state = 2u;
        } else {
            const f64 ratio = static_cast<f64>(part.hp) / static_cast<f64>(std::max<i32>(1, part.max_hp));
            if (ratio <= kDodaiLowHpRatio) {
                part.script_id = kDodaiDamagedScript;
                tile_state = 1u;
            } else {
                part.script_id = kDodaiIntactScript;
                tile_state = 0u;
            }
        }
    };
    update_dodai(ctx.parts[1], ctx.dodai_right_tile);
    update_dodai(ctx.parts[2], ctx.dodai_left_tile);
    ctx.saved_boss_hp = ctx.parts[0].hp;
    ctx.saved_right_dodai_hp = ctx.parts[1].hp;
    ctx.saved_left_dodai_hp = ctx.parts[2].hp;
}

// Shared retreat flee step handlers (used via detail::StepRetreatFlee).
void StepFleeStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = ctx.boss_id == 2u ? kNueFleeScript : 0u;
    ctx.SetFlag(BossFlag::RetreatFleeing);
    ctx.sub_step = 1u;
}

void StepFleeFinish(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.battle_result |= BossRules::kBattleResultVictory;
    if (ctx.boss_id == 2u) ctx.active_dialogue_id = kNueDialogueFlee;
    ctx.sub_step = 2u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kRetreatFleeSteps{{
    StepFleeStart,
    StepFleeFinish,
    nullptr,
    nullptr,
}};

// Shared cast overlay lifecycle steps (BOSS036 / BOSS050 / BOSS052).
void StepCastOverlayInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.cast_overlay_active = true;
    ctx.work_timer = 2u;
    ctx.sub_step = 1u;
}

void StepCastOverlayTick(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer > 0u) {
        --ctx.work_timer;
    } else {
        ctx.sub_step = 2u;
    }
}

void StepCastOverlayEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.cast_overlay_active = false;
    ctx.sub_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kCastOverlaySteps{{
    StepCastOverlayInit,
    StepCastOverlayTick,
    StepCastOverlayEnd,
    nullptr,
}};

} // namespace

} // namespace bof3::story::boss

namespace bof3::story::boss::detail {

void SyncDependentParts(BossState& ctx, usize master_idx) noexcept {
    if (master_idx >= ctx.part_count || master_idx >= kMaxBossParts) return;
    const bool master_alive = ctx.parts[master_idx].hp > 0;
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (i != master_idx) ctx.parts[i].alive = master_alive && ctx.parts[i].hp > 0;
    }
}

void StepRetreatFlee(const BossEncounter& program, BossState& ctx, u16 flee_sound_id) {
    if (!ctx.retreat_triggered) return;
    if (!ctx.HasFlag(BossFlag::RetreatArmed)) {
        ctx.SetFlag(BossFlag::RetreatArmed);
        ctx.last_sound_id = flee_sound_id;
    }
    (void)bof3::DispatchByteFrom(kRetreatFleeSteps, 0u, ctx.sub_step, program, ctx);
}

void StepCastOverlayLifecycle(const BossEncounter& program, BossState& ctx, u16 se_id, u8 active_script_id) {
    if (!ctx.cast_overlay_active) return;
    const usize overlay_idx = ctx.part_count > 0u ? static_cast<usize>(ctx.part_count - 1u) : 0u;
    if (overlay_idx < kMaxBossParts && program.parts[overlay_idx].overlay_layer) {
        ctx.parts[overlay_idx].alive = ctx.parts[0].hp > 0;
        ctx.parts[overlay_idx].script_id = active_script_id;
    }
    if (ctx.sub_step == 1u && ctx.work_timer == 0u) ctx.last_sound_id = se_id;
    (void)bof3::DispatchByteFrom(kCastOverlaySteps, 0u, ctx.sub_step, program, ctx);
}

BossEndingDecision BuildVictoryEnding(BossState& ctx, u8 result_flags, bool set_sub_step, u8 sub_step,
                                      bool set_script_var0, u8 script_var0, bool set_bgm, u8 bgm_id,
                                      bool bgm_before_exit, bool set_no_bgm, bool send_party_pose) noexcept {
    ctx.battle_result = result_flags;
    BossEndingDecision out{};
    if ((result_flags & BossRules::kBattleResultVictory) != 0u) {
        out.exit = BossEndingExit::Victory;
        out.set_sub_step = set_sub_step;
        out.sub_step = sub_step;
        out.set_script_var0 = set_script_var0;
        out.script_var0 = script_var0;
        out.set_bgm = set_bgm;
        out.bgm_id = bgm_id;
        out.bgm_before_exit = bgm_before_exit;
        out.set_no_bgm = set_no_bgm;
        out.send_party_pose = send_party_pose;
        return out;
    }
    out.exit = BossEndingExit::Defeat;
    return out;
}

} // namespace bof3::story::boss::detail

namespace bof3::story::boss {

f64 BossHpRatio(const BossEncounter& program, const BossState& ctx) noexcept {
    i64 total_hp = 0;
    i64 total_max = 0;
    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (!program.parts[i].targetable) continue;
        total_hp += std::max<i32>(0, ctx.parts[i].hp);
        total_max += std::max<i32>(1, ctx.parts[i].max_hp);
    }
    if (total_max <= 0) return 0.0;
    return std::clamp(static_cast<f64>(total_hp) / static_cast<f64>(total_max), 0.0, 1.0);
}

void InitBoss(const BossEncounter& program, BossState& ctx) {
    PsxPrimEmitter* const saved_emitter = ctx.prim_emitter;
    const u8 saved_variant = ctx.encounter_variant;
    ctx = BossState{};
    ctx.boss_id = program.boss_id;
    ctx.encounter_variant = saved_variant;
    ctx.prim_emitter = saved_emitter;
    ctx.part_count = std::clamp<u8>(program.part_count, 1u, static_cast<u8>(kMaxBossParts));
    for (usize i = 0u; i < ctx.part_count; ++i) {
        ctx.parts[i] = BossPartState{
            .hp = kDefaultPartMaxHp,
            .max_hp = kDefaultPartMaxHp,
            .scene_record = program.parts[i].scene_record,
            .script_id = program.parts[i].script_id,
            .alive = true,
            .mirror = false,
        };
    }
}

void OnBossEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    ctx.active_battler = active_battler;
    (void)ability_id;
    if (evt == BossEvent::BattleReset) InitBoss(program, ctx);
}

void TickBoss(const BossEncounter& program, BossState& ctx) {
    ++ctx.tick;

    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (program.parts[i].targetable && ctx.parts[i].hp <= 0) {
            ctx.parts[i].hp = 0;
            ctx.parts[i].alive = false;
        }
    }

    const f64 hp_ratio = BossHpRatio(program, ctx);
    const BossPhaseHint hint = BossRules::EvaluatePhaseHint(program.boss_id, hp_ratio);
    ctx.phase_tier = hint.phase_tier;
    ctx.allow_signature = hint.allow_signature;
    ctx.escalate_aoe = hint.escalate_aoe;

    if (program.has_retreat_hp && !ctx.retreat_triggered && hp_ratio <= kRetreatHpThreshold) {
        ctx.retreat_triggered = true;
    }

    if (ctx.prim_emitter != nullptr) {
        for (usize i = 0u; i < count; ++i) {
            if (!ctx.parts[i].alive && program.parts[i].targetable) continue;
            detail::EmitPartQuad(program, ctx, i, *ctx.prim_emitter);
        }
        if (program.emits_overlay_prims) detail::EmitOverlayAccent(*ctx.prim_emitter);
    }
}

BossEndingDecision DecideBossEnding(const BossEncounter& program, BossState& ctx, u8 result_flags, u8 script_var0) {
    ctx.battle_result = result_flags;
    BossEndingDecision decision = BossRules::EvaluateEnding(program.boss_id, result_flags, script_var0);
    if (decision.exit == BossEndingExit::None) {
        decision.exit =
            (result_flags & BossRules::kBattleResultVictory) != 0u ? BossEndingExit::Victory : BossEndingExit::Defeat;
    }
    return decision;
}

// --- BOSS001: Gary & Mogu (Dauna Mine prologue) ---
void InitGaryMogu(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.ryu_dragon_form = true;
}

void OnGaryMoguEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    HandlePrologueWhelpEvent(program, ctx, evt, active_battler, ability_id, true);
}

void TickGaryMogu(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.HasFlag(BossFlag::GaryMoguCharred) && !ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kGaryMoguCollapseSteps, 0u, ctx.defeat_sub_step, program, ctx);
    }
}

BossEndingDecision DecideGaryMoguEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    BossEndingDecision out{.exit = BossEndingExit::ToArea, .set_sub_step = true};
    out.sub_step = (result_flags & BossRules::kBattleResultVictory) == 0u ? kGaryMogu.defeat_scenario_sub_step : 1u;
    return out;
}

// --- BOSS002: Nue (Mt. Glaus retreat / Nue Cave rematch / Sample 1) ---
void OnNueEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && ctx.encounter_variant == 0u &&
        (ctx.battle_result & BossRules::kBattleResultVictory) != 0u) {
        ctx.active_dialogue_id = kNueDialogueFlee;
    }
}

void TickNueRetreat(const BossEncounter& program, BossState& ctx) {
    if (ctx.part_count >= 2u) ctx.parts[1].alive = ctx.parts[0].hp > 0;
    TickBoss(program, ctx);
    if (ctx.encounter_variant == 0u) detail::StepRetreatFlee(program, ctx, kEnemySeTwo);
}

BossEndingDecision DecideNueEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                   u8 /*script_var0*/) {
    const u8 combined = static_cast<u8>(result_flags | ctx.battle_result);
    const bool won = (combined & kResultVictoryOrRetreatMask) != 0u;
    const u8 effective = won ? BossRules::kBattleResultVictory : 0u;
    if (ctx.encounter_variant == 1u) {
        return detail::BuildVictoryEnding(ctx, effective, false, 0u, true, kNueCaveVar0, true, kNueCaveBgm);
    }
    if (ctx.encounter_variant == 2u) {
        return detail::BuildVictoryEnding(ctx, result_flags, true, kScriptStepSample, false, 0u);
    }
    return detail::BuildVictoryEnding(ctx, effective, false, 0u, true, kNueMtGlausVar0, true, kNueMtGlausBgm);
}

// --- BOSS004: Mine Crew (Miner / Engineer / Foreman) ---
void InitMineCrew(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.ryu_dragon_form = true;
}

void OnMineCrewEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    HandlePrologueWhelpEvent(program, ctx, evt, active_battler, ability_id, false);
}

void TickMineCrew(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.HasFlag(BossFlag::GaryMoguCharred) && (!ctx.parts[0].alive || !ctx.parts[1].alive)) {
        (void)bof3::DispatchByteFrom(kMineCrewCollapseSteps, 0u, ctx.defeat_sub_step, program, ctx);
    }
}

BossEndingDecision DecideMineCrewEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    BossEndingDecision out{.exit = BossEndingExit::ToArea, .set_sub_step = true};
    if ((result_flags & BossRules::kBattleResultVictory) == 0u) {
        out.sub_step = kMineCrewDefeatSubStep;
        if (ctx.encounter_variant == 1u) {
            out.set_party_order = true;
            out.party_order = kMineCrewDefeatOrder;
        }
        return out;
    }
    out.sub_step = 1u;
    return out;
}

// --- BOSS007: Operator & Mine Worker ---
void InitOperator(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.ryu_dragon_form = true;
    ctx.operator_damage_nulled = true;
}

void OnOperatorEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    switch (evt) {
    case BossEvent::BattleReset:
        ctx.ryu_dragon_form = true;
        ctx.operator_damage_nulled = true;
        break;
    case BossEvent::RestartBegin:
        if (ctx.reprisal_pending && ctx.target_selector == 0u) ctx.SetFlag(BossFlag::ReprisalArmed);
        break;
    case BossEvent::RestartEnd:
        if (ctx.HasFlag(BossFlag::ReprisalArmed)) {
            ctx.forced_ability = true;
            ctx.forced_ability_id = kGaryMogu.whelp_breath_ability;
            ctx.target_selector = kTargetEnemySide;
        }
        break;
    case BossEvent::ActionStart:
        if (active_battler == 0u && ability_id == kGaryMogu.whelp_breath_ability) {
            ctx.battle_result |= kResultCharredBit;
            ctx.ryu_dragon_form = false;
            ctx.work_timer = kOperatorTurnDelay;
            ctx.parts[0].script_id = kOperatorRyuBreathScript;
        }
        break;
    case BossEvent::TurnEnd:
        if ((ctx.battle_result & kResultCharredBit) != 0u && ctx.work_timer > 0u) {
            --ctx.work_timer;
            ctx.event_pending = ctx.work_timer > 0u;
        } else {
            ctx.event_pending = false;
        }
        break;
    case BossEvent::Tick:
        if (ctx.rei_low_hp) ctx.ryu_dragon_form = false;
        break;
    case BossEvent::EffectsLoaded:
        break;
    }
}

void TickOperator(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyStandardPhaseScript(program, ctx);
}

BossEndingDecision DecideOperatorEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    BossEndingDecision out{.exit = BossEndingExit::ToArea, .set_sub_step = true, .set_party_order = true};
    if ((result_flags & BossRules::kBattleResultVictory) == 0u) {
        out.party_order = kOperatorDefeatOrder;
        out.sub_step = kOperatorDefeatSubStep;
        return out;
    }
    out.party_order = kOperatorVictoryOrder;
    out.sub_step = 1u;
    out.set_bgm = true;
    out.bgm_id = kOperatorVictoryBgm;
    out.set_no_bgm = true;
    return out;
}

// --- BOSS008: Arena Challengers (Torast / Kassen / Galtel / Doksen) ---
void OnArenaChallengerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                            u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
}

void TickArenaChallenger(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kChallengerDissolveSteps, 0u, ctx.defeat_sub_step, program, ctx);
    } else {
        ApplyStandardPhaseScript(program, ctx);
    }
}

BossEndingDecision DecideArenaChallengerEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                               u8 /*script_var0*/) {
    const usize v = static_cast<usize>(ctx.encounter_variant) % kStepTable4;
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kChallengerVictoryVar0[v]);
}

// --- BOSS012: Amalgam (Barrier toggle + Palette animation + Vertical wipe death) ---
void InitAmalgam(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.palette_anim_active = true;
    if (ctx.prim_emitter != nullptr) {
        (void)ctx.prim_emitter->AllocPaletteFade(ctx.boss_id, kAmalgamPaletteR, kAmalgamPaletteG, kAmalgamPaletteB, 1u);
    }
}

void OnAmalgamEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::TurnEnd) ctx.ToggleFlag(BossFlag::AmalgamBarrier);
}

void TickAmalgam(const BossEncounter& program, BossState& ctx) {
    if (ctx.part_count >= 2u) ctx.parts[1].alive = ctx.HasFlag(BossFlag::AmalgamBarrier) && ctx.parts[0].hp > 0;
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kAmalgamDeathSteps, 0u, ctx.defeat_sub_step, program, ctx);
    }
}

BossEndingDecision DecideAmalgamEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                       u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kAmalgamVictoryVar0, false, 0u, false, true);
}

// --- BOSS013: Balio & Sunder I (Capture) & II (Rescue with Captive Nina) ---
void InitBalioSunder(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.parts[0].scene_record = kBalioSceneRecord;
    ctx.parts[0].mirror = true;
    if (ctx.part_count > 1u) {
        ctx.parts[1].scene_record = kSunderSceneRecord;
        ctx.parts[1].mirror = true;
    }
    if (ctx.part_count > 2u) {
        ctx.parts[2].scene_record = kNinaSceneRecord;
        ctx.parts[2].alive = ctx.encounter_variant == 1u;
    }
    ctx.nina_escape_turns = kDefaultNinaEscapeTurns;
}

void OnBalioSunderEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                        u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (ctx.encounter_variant != 1u) return;

    switch (evt) {
    case BossEvent::RestartBegin: {
        const f64 ratio = BossHpRatio(program, ctx);
        if (ratio <= kRetreatHpThreshold) ctx.SetFlag(BossFlag::HorsemanLowHp);
        break;
    }
    case BossEvent::ActionStart:
        if (active_battler == 0u && !ctx.HasFlag(BossFlag::NinaFreed)) {
            ctx.active_dialogue_id = kBalioDialogueBlockAttack;
            ctx.forced_ability = false;
        }
        break;
    case BossEvent::TurnEnd:
        if (!ctx.HasFlag(BossFlag::NinaRevealed)) {
            if (ctx.nina_escape_turns > 0u) --ctx.nina_escape_turns;
            if (ctx.nina_escape_turns == 0u) {
                ctx.SetFlag(BossFlag::NinaRevealed | BossFlag::NinaFreed);
                if (ctx.part_count > 2u) ctx.parts[2].script_id = kNinaRevealedScript;
            }
        }
        if (ctx.HasFlag(BossFlag::NinaFreed)) {
            if (!ctx.HasFlag(BossFlag::BalioSpokeFreed)) {
                ctx.SetFlag(BossFlag::BalioSpokeFreed);
                ctx.active_dialogue_id = kBalioDialogueBalioFreed;
            } else if (!ctx.HasFlag(BossFlag::SunderSpokeFreed)) {
                ctx.SetFlag(BossFlag::SunderSpokeFreed);
                ctx.active_dialogue_id = kBalioDialogueSunderFreed;
            } else if (ctx.HasFlag(BossFlag::HorsemanLowHp) && !ctx.HasFlag(BossFlag::SunderSpokeRetreat)) {
                ctx.SetFlag(BossFlag::SunderSpokeRetreat);
                ctx.active_dialogue_id = kBalioDialogueSunderLow;
            } else if (ctx.HasFlag(BossFlag::SunderSpokeRetreat) && !ctx.HasFlag(BossFlag::BalioRetreating)) {
                ctx.SetFlag(BossFlag::BalioRetreating);
                ctx.active_dialogue_id = kBalioDialogueBalioRetreat;
            } else if (ctx.HasFlag(BossFlag::BalioRetreating)) {
                ctx.active_dialogue_id = kBalioDialogueSunderRetreat;
                ctx.retreat_triggered = true;
            }
        }
        break;
    case BossEvent::Tick:
    case BossEvent::EffectsLoaded:
    case BossEvent::RestartEnd:
    case BossEvent::BattleReset:
        break;
    }
}

void TickBalioSunder(const BossEncounter& program, BossState& ctx) {
    if (ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
        for (usize i = 0u; i < ctx.part_count && i < kMaxBossParts; ++i) {
            if (program.parts[i].targetable) ctx.parts[i].hp = std::max(ctx.parts[i].hp, 1);
        }
    }
    TickBoss(program, ctx);
    if (ctx.encounter_variant == 1u && ctx.HasFlag(BossFlag::NinaFreed)) {
        (void)bof3::DispatchByteFrom(kNinaFleeSteps, 0u, ctx.sub_step, program, ctx);
    }
}

BossEndingDecision DecideBalioSunderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                           u8 script_var0) {
    BossEndingDecision decision = DecideBossEnding(program, ctx, result_flags, script_var0);
    const bool is_rescue = ctx.encounter_variant == 1u;
    if ((result_flags & BossRules::kBattleResultVictory) == 0u || ctx.HasFlag(BossFlag::BalioCaptureClamp)) {
        decision.exit = BossEndingExit::ToArea;
        decision.set_sub_step = true;
        decision.sub_step = 1u;
        decision.set_script_var0 = true;
        decision.script_var0 = is_rescue ? kBalioRescueLossVar0 : kBalioCaptureVar0;
        if (!is_rescue) {
            decision.set_party_order = true;
            decision.party_order = kBalioCaptureOrder;
        } else {
            decision.set_bgm = true;
            decision.bgm_id = kBalioRescueBgm;
        }
        return decision;
    }
    decision.set_script_var0 = true;
    decision.script_var0 = is_rescue ? kBalioRescueWinVar0 : kBalioCaptureVar0;
    if (is_rescue) {
        decision.set_bgm = true;
        decision.bgm_id = kBalioRescueBgm;
    }
    return decision;
}

// --- BOSS014: Rocky (and Sample 8) ---
void OnRockyEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = ctx.encounter_variant == 1u ? kEnemySeBase : kEnemySeOne;
}

void TickRocky(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyStandardPhaseScript(program, ctx);
}

BossEndingDecision DecideRockyEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    if (ctx.encounter_variant == 1u) {
        return detail::BuildVictoryEnding(ctx, result_flags, true, kScriptStepSample, false, 0u);
    }
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kRockyVictoryVar0);
}

// --- BOSS015: Pooch ---
void OnPoochEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeOne;
}

void TickPooch(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyStandardPhaseScript(program, ctx);
}

BossEndingDecision DecidePoochEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kPoochVictoryVar0);
}

// --- BOSS017: Mutant (Core + Left + Right) ---
void OnMutantEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
}

void TickMutant(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    detail::SyncDependentParts(ctx, 0u);
    ApplyStandardPhaseScript(program, ctx);
    if (ctx.part_count > 2u && (!ctx.parts[1].alive || !ctx.parts[2].alive) && ctx.parts[0].alive) {
        ctx.escalate_aoe = true;
    }
}

BossEndingDecision DecideMutantEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                      u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kMutantVictoryVar0);
}

// --- BOSS018: Contest Arena (Claw / Cawer / Patrio + Left/Right Dodai Platforms) ---
void InitContestDodai(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.dodai_right_tile = 0u;
    ctx.dodai_left_tile = 0u;
    if (ctx.encounter_variant == 2u) {
        ctx.SetFlag(BossFlag::EntranceDone);
        ctx.mode_step = 2u;
    }
}

void OnContestDodaiEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                         u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && ctx.target_selector == kContestDodgeFrom) {
        ctx.target_selector = kContestDodgeTo;
    } else if (evt == BossEvent::RestartBegin || evt == BossEvent::RestartEnd) {
        SyncContestDodaiState(ctx);
        if (!ctx.parts[0].alive) ctx.battle_result |= BossRules::kBattleResultVictory;
        if (ctx.part_count > 1u && !ctx.parts[1].alive) {
            ctx.SetFlag(BossFlag::RightDodaiCollapsed);
            ctx.battle_result |= BossRules::kBattleResultVictory;
        }
        if (ctx.part_count > 2u && !ctx.parts[2].alive) {
            ctx.SetFlag(BossFlag::LeftDodaiCollapsed);
        }
    }
}

void TickContestDodai(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.HasFlag(BossFlag::EntranceDone)) {
        (void)bof3::DispatchByteFrom(kEntranceSteps, 0u, ctx.mode_step, program, ctx);
    }
    SyncContestDodaiState(ctx);
    if (ctx.part_count > 1u && !ctx.parts[1].alive) ctx.SetFlag(BossFlag::RightDodaiCollapsed);
    if (ctx.part_count > 2u && !ctx.parts[2].alive) ctx.SetFlag(BossFlag::LeftDodaiCollapsed);
}

BossEndingDecision DecideContestDodaiEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                            u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    if ((result_flags & BossRules::kBattleResultVictory) != 0u) {
        const usize v = static_cast<usize>(ctx.encounter_variant) % kStepTable4;
        const u8 sub_step =
            ctx.HasFlag(BossFlag::RightDodaiCollapsed) ? kContestDodaiWinSubStep : kContestVictorySubSteps[v];
        return detail::BuildVictoryEnding(ctx, result_flags, true, sub_step, false, 0u);
    }
    if (ctx.HasFlag(BossFlag::LeftDodaiCollapsed)) {
        return BossEndingDecision{.exit = BossEndingExit::Defeat};
    }
    return BossEndingDecision{
        .exit = BossEndingExit::ToArea,
        .set_sub_step = true,
        .sub_step = kContestSwitchSubStep,
        .set_party_order = true,
        .party_order = kContestHeroOrderBase,
    };
}

// --- BOSS021: Contest Emitai & Golem (Arena-wide Silence) ---
void OnContestEmitaiEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                          u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::Tick || evt == BossEvent::ActionStart) {
        ctx.SetFlag(BossFlag::ArenaSilenceActive);
        ctx.silence_mask = kAllSlotsSilenceMask;
        ctx.forced_ability = false;
    }
}

void TickContestEmitai(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ctx.SetFlag(BossFlag::ArenaSilenceActive);
    ctx.silence_mask = kAllSlotsSilenceMask;
    if (!ctx.parts[0].alive) {
        ctx.parts[0].script_id = kEmitaiDefeatScript;
        ctx.parts[0].mirror = false;
    }
}

BossEndingDecision DecideContestEmitaiEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                             u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kEmitaiVictoryVar0);
}

// --- BOSS022: Contest Garr (Entrance 0x153 -> Always ToArea) ---
void InitContestGarr(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.parts[0].scene_record = kContestGarrEntranceRecord;
    ctx.parts[0].script_id = 0u;
    ctx.parts[0].mirror = false;
}

void OnContestGarrEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                        u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
}

void TickContestGarr(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    (void)bof3::DispatchByteFrom(kEntranceSteps, 0u, ctx.mode_step, program, ctx);
}

BossEndingDecision DecideContestGarrEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                           u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    ctx.parts[0].scene_record = kContestGarrRestoreRecord;
    ctx.parts[0].script_id = kContestGarrRestoreScript;
    ctx.parts[0].mirror = false;
    return BossEndingDecision{
        .exit = BossEndingExit::ToArea,
        .set_script_var0 = true,
        .script_var0 = kContestGarrVar0,
        .set_party_order = true,
        .party_order = kContestGarrPartyOrder,
        .set_bgm = true,
        .bgm_before_exit = true,
        .bgm_id = kContestGarrBgm,
        .set_no_bgm = true,
        .clear_keep_bgm = true,
    };
}

// --- BOSS023: Bully Trio (Per-slot script/sound variants) ---
void InitBullyTrio(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    if (ctx.part_count > 0u) ctx.parts[0].script_id = 2u;
    if (ctx.part_count > 1u) ctx.parts[1].script_id = 1u;
    if (ctx.part_count > 2u) ctx.parts[2].script_id = 1u;
}

void OnBullyTrioEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) {
        if (active_battler == 0u) {
            ctx.last_sound_id = kEnemySeBase;
        } else if (active_battler == 1u) {
            ctx.last_sound_id = kEnemySeOne;
        } else {
            ctx.last_sound_id = kEnemySeTwo;
        }
    }
}

void TickBullyTrio(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyStandardPhaseScript(program, ctx);
}

BossEndingDecision DecideBullyTrioEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                         u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kBullyVictoryVar0);
}

// --- BOSS024: Stallion (Single-use 45% HP regen + Sample 10) ---
void OnStallionEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeOne;
}

void TickStallion(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) detail::SyncDependentParts(ctx, 0u);
    const f64 ratio = BossHpRatio(program, ctx);
    if (!ctx.HasFlag(BossFlag::StallionRegenUsed) && ratio > 0.0 && ratio <= kStallionRegenRatio) {
        ctx.SetFlag(BossFlag::StallionRegenUsed);
        const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
        for (usize i = 0u; i < count; ++i) {
            if (ctx.parts[i].hp > 0) {
                const i32 heal = std::max<i32>(1, (ctx.parts[i].max_hp * kStallionRegenPct) / kPctDivisor);
                ctx.parts[i].hp = std::min(ctx.parts[i].max_hp, ctx.parts[i].hp + heal);
            }
        }
    }
}

BossEndingDecision DecideStallionEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    if (ctx.encounter_variant == 1u) {
        return detail::BuildVictoryEnding(ctx, result_flags, true, kScriptStepSample, false, 0u);
    }
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kStallionVictoryVar0, true,
                                      kStallionVictoryBgm, true, true);
}

// --- BOSS025: Beyd Training I/II & Zig Duel ---
void InitBeydZigDuel(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.round = 1u;
    ctx.turn_cursor = 0u;
    ctx.target_selector = ctx.encounter_variant == 0u ? kZigDuelTargetBeyd : kZigDuelTargetZig;
}

void OnBeydZigDuelEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                        u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (ctx.encounter_variant == 1u) {
        // Beyd Training 1: 7-turn scripted tutorial.
        if (evt == BossEvent::RestartBegin) {
            StepTraining1Turn(program, ctx);
            if (ctx.turn_cursor + 1u < kTraining1TurnCount) ++ctx.turn_cursor;
        }
        return;
    }
    if (ctx.encounter_variant == 2u) {
        // Beyd Training 2: 20-round endurance test.
        if (evt == BossEvent::TurnEnd) {
            ++ctx.round;
            if (ctx.round >= kTraining2MaxRound) ctx.battle_result |= kResultCharredBit;
        } else if (evt == BossEvent::RestartBegin && active_battler == 0u) {
            ++ctx.training_defend_hits;
        }
        return;
    }
    // Variant 0: Zig Duel.
    if (evt == BossEvent::RestartBegin) {
        if (!ctx.parts[0].alive) {
            ctx.SetFlag(BossFlag::DuelBeydKo);
            ctx.battle_result |= kResultCharredBit;
        } else if (ctx.part_count > 1u && !ctx.parts[1].alive) {
            ctx.SetFlag(BossFlag::DuelZigKo);
            ctx.battle_result |= kResultCharredBit;
        } else if (active_battler == 0u && ability_id != 0u && !ctx.HasFlag(BossFlag::ZigTaunting)) {
            ctx.SetFlag(BossFlag::DuelPlayerInterfered);
            ctx.battle_result |= kResultCharredBit;
        }
    } else if (evt == BossEvent::TurnEnd && ctx.HasFlag(BossFlag::ZigTauntPending)) {
        ctx.ClearFlag(BossFlag::ZigTauntPending);
        ctx.SetFlag(BossFlag::ZigTaunting);
        if (ctx.part_count > 1u) ctx.parts[1].script_id = kZigTauntScript;
    }
}

void TickBeydZigDuel(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.encounter_variant == 1u) {
        if (!ctx.parts[0].alive) {
            ctx.parts[0].script_id = kBeydDeathScript;
            ctx.active_dialogue_id = kTraining1DefeatDialogue;
        }
        return;
    }
    if (ctx.encounter_variant == 2u) {
        if (ctx.prim_emitter != nullptr) detail::EmitTurnCounterHud(ctx, *ctx.prim_emitter);
        return;
    }
    if (!ctx.parts[0].alive) {
        ctx.parts[0].script_id = kBeydDeathScript;
        ctx.SetFlag(BossFlag::DuelBeydKo);
    }
    if (ctx.part_count > 1u && !ctx.parts[1].alive) {
        ctx.parts[1].script_id = kZigDeathScript;
        ctx.SetFlag(BossFlag::DuelZigKo);
    }
}

BossEndingDecision DecideBeydZigDuelEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                           u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    if (ctx.encounter_variant == 1u) {
        return BossEndingDecision{.exit = BossEndingExit::ToArea, .set_sub_step = true, .sub_step = kTraining1SubStep};
    }
    if (ctx.encounter_variant == 2u) {
        return BossEndingDecision{.exit = BossEndingExit::ToArea,
                                  .set_script_var0 = true,
                                  .script_var0 = kTraining2Var0,
                                  .send_party_pose = true};
    }
    u8 duel_sub = kZigDuelZigKoSubStep;
    if (ctx.HasFlag(BossFlag::DuelPlayerInterfered)) {
        duel_sub = kZigDuelInterfereSubStep;
    } else if (ctx.HasFlag(BossFlag::DuelBeydKo) || (result_flags & BossRules::kBattleResultVictory) == 0u) {
        duel_sub = kZigDuelBeydKoSubStep;
    }
    return BossEndingDecision{
        .exit = BossEndingExit::ToArea,
        .set_sub_step = true,
        .sub_step = duel_sub,
        .send_party_pose = true,
    };
}

// --- BOSS028: Garr Arena (4-step airborne drop & bounce attack) ---
void OnGarrArenaEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && !ctx.HasFlag(BossFlag::DropActive)) {
        ctx.SetFlag(BossFlag::DropActive);
        ctx.sub_step = 0u;
    }
}

void TickGarrArena(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.HasFlag(BossFlag::DropActive) && ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kGarrDropSteps, 0u, ctx.sub_step, program, ctx);
        if (ctx.prim_emitter != nullptr) detail::EmitDropEffect(ctx, kGarrArenaRecord, *ctx.prim_emitter);
    } else if (ctx.part_count > 1u) {
        ctx.parts[1].alive = false;
    }
}

BossEndingDecision DecideGarrArenaEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                         u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kGarrArenaVictoryVar0);
}

// --- Prologue Gary & Mogu (BOSS001) Compatibility Controller (render/scene/battle.cpp & transitions.cpp) ---
void GaryMoguBoss::Reset(GaryMoguEncounterState& state) noexcept {
    state = GaryMoguEncounterState{};
    state.gary.active_scripts = kGaryMogu.gary_scripts;
    state.mogu.active_scripts = kGaryMogu.mogu_scripts;
}

void GaryMoguBoss::OnBattleEvent(GaryMoguEncounterState& state, BossEvent evt, u8 active_battler, u16 ability_id,
                                 bool reprisal_pending, u8 target_selector) noexcept {
    switch (evt) {
    case BossEvent::ActionStart:
        if (active_battler == 0u && ability_id == kGaryMogu.whelp_breath_ability) {
            state.gary_hp = 1;
            state.gary_max_hp = 1;
            state.mogu_hp = 1;
            state.mogu_max_hp = 1;
            state.ryu_dragon_form = false;
        }
        break;
    case BossEvent::RestartBegin:
        if (reprisal_pending && target_selector == 0u) state.boss_flags |= 1u;
        break;
    case BossEvent::RestartEnd:
        if ((state.boss_flags & 1u) != 0u) state.force_whelp_breath = true;
        break;
    case BossEvent::BattleReset:
        state.ryu_dragon_form = true;
        break;
    case BossEvent::TurnEnd:
    case BossEvent::Tick:
    case BossEvent::EffectsLoaded:
        break;
    }
}

void GaryMoguBoss::StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                    spells::PsxPrimEmitter* emitter) {
    if (state.gary.collapse_step == 0u) {
        if (emitter != nullptr) emitter->EmitAreaCellSetPalette(kGaryMogu.gary_cell, kGaryMogu.charred_palette);
        state.gary.collapse_step = 1u;
    } else if (state.gary.collapse_step == 1u && state.work_timer == 0u) {
        ApplyCharredActorState(state.gary, sampled_height, kGaryMogu.gary_charred_scripts, 1u);
        state.battle_result |= kGaryMogu.battle_result_charred_bit;
        if (emitter != nullptr) emitter->EmitAreaCellSetPalette(kGaryMogu.floor_cell, kGaryMogu.charred_palette);
    }
}

void GaryMoguBoss::StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept {
    if (state.mogu.collapse_step == 0u) {
        state.work_timer = kGaryMogu.mogu_char_timer;
        state.mogu.collapse_step = 1u;
    } else if (state.mogu.collapse_step == 1u) {
        if (state.work_timer > 0u) --state.work_timer;
        if (state.work_timer == 0u) {
            ApplyCharredActorState(state.mogu, sampled_height, kGaryMogu.mogu_charred_scripts, 0u);
        }
    }
}

GaryMoguEndingResult GaryMoguBoss::ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                      u8 current_sub_step, bool defeat) noexcept {
    (void)state;
    if (defeat) {
        return {kGaryMogu.defeat_scenario_step, kGaryMogu.defeat_scenario_sub_step, true};
    }
    return {current_step, static_cast<u8>(current_sub_step + 1u), true};
}

void GaryMoguBoss::EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept {
    for (auto [actor, script_id] :
         std::array<std::pair<GaryMoguActorState*, u8>, 2u>{{{&state.gary, 1u}, {&state.mogu, 0u}}}) {
        actor->visible_in_area = true;
        actor->scene_record = kGaryMogu.charred_scene_record;
        actor->mirror = false;
        actor->script_id = script_id;
        actor->charred = true;
    }
}

} // namespace bof3::story::boss
