// [bof3:boss.adult] Adult/Late boss encounter state machines (BOSS029..BOSS055).
// Source: bof3-decomp src/overlays/boss/boss029/16/ .. boss055/16/
#include "bosses_internal.hpp"

#include <algorithm>
#include <array>

namespace bof3::story::boss {
namespace {

constexpr usize kStepTable4 = 4u;
constexpr usize kStepTable8 = 8u;
constexpr usize kStepTable10 = 10u;
constexpr u8 kStepThree = 3u;
constexpr u8 kStepFour = 4u;
constexpr u8 kStepFive = 5u;
constexpr u8 kStepSix = 6u;

constexpr u8 kResultVictoryOrRetreatMask = 0x06u;
constexpr u8 kSampleSubStep = 5u;
constexpr u16 kEnemySeZero = 0x0600u;
constexpr u16 kEnemySeOne = 0x0601u;
constexpr u16 kEnemySeTwo = 0x0602u;
constexpr u16 kEnemySeThree = 0x0603u;
constexpr u16 kEnemySeFour = 0x0604u;
constexpr u16 kTargetEnemySide = 0x80u;

// BOSS029..032 constants.
constexpr u8 kDolphinSubStep = 0x1Cu;
constexpr u8 kDolphinBgm = 0x62u;
constexpr u8 kGisshanSubStep = 0x0Cu;
constexpr u8 kGisshanBgm = 0x5Au;
constexpr u8 kGarrShrineWinSubStep = 0x14u;
constexpr u8 kDragonZombieSubStep = 0x0Eu;
constexpr u8 kDragonZombieBgm = 0x6Bu;

// BOSS033 Guardian dive attack constants.
constexpr u8 kGuardianSubStep = 8u;
constexpr u16 kGuardianAfterimages = 16u;
constexpr i32 kGuardianAscendStep = 0x1000;
constexpr i32 kGuardianAscendPeak = 0x4000;
constexpr i32 kGuardianChargeStep = 0x800;
constexpr i32 kGuardianChargeGoal = 0x3000;
constexpr i32 kGuardianArcStartVz = 0x40;
constexpr i32 kGuardianArcGravity = -8;
constexpr u8 kGuardianScriptWindup = 3u;
constexpr u8 kGuardianScriptCharge = 4u;
constexpr u8 kGuardianScriptImpact = 5u;

// BOSS034 Mikba spin defeat constants.
constexpr u16 kMikbaFlashTicks = 8u;
constexpr u8 kSpinTimerIncrementMask = 7u;
constexpr u8 kMikbaHumanScriptId = 8u;
constexpr i32 kMikbaFlashRgb = 0xFF;

// BOSS035..049 constants.
constexpr u16 kGaistTargetSlot = 3u;
constexpr u8 kGaistSubStep = 21u;
constexpr u8 kAnglerSubStep = 8u;
constexpr i32 kAnglerLungeStep = 0x4000;
constexpr i32 kAnglerLungeMax = 0x30000;
constexpr u8 kElderSubStep = 28u;
constexpr u8 kAmmoniteSubStep = 0x20u;
constexpr u8 kAmmoniteVar0 = 5u;
constexpr u8 kAmmoniteBgm = 0x77u;
constexpr u8 kHugeSlugSubStep = 38u;
constexpr u8 kManmoSubStep = 10u;

// BOSS050..054 constants.
constexpr u8 kArchmageSubStep = 0x10u;
constexpr u8 kArchmageBgm = 0x8Cu;
constexpr u8 kChimeraSubStep = 15u;
constexpr u16 kChimeraStrikeTimer = 45u;
constexpr u8 kTeepoSubStep = 0x1Au;
constexpr u8 kTeepoCastScript = 4u;
constexpr u8 kTeepoDefeatScript = 3u;
constexpr u8 kDragonLordVar0 = 50u;
constexpr u16 kDragonLordRecord = 467u;
constexpr u16 kDragonLordSoundDelay = 8u;
constexpr i32 kDragonLordDropStartZ = 0x800;
constexpr i32 kDragonLordDropFloorZ = 0x180;
constexpr i32 kDragonLordDropGravity = -16;
constexpr u8 kDragonLordDropScript = 3u;

// BOSS055 Myria final boss constants (matching boss055/16/overlay_header.c).
constexpr u8 kMyriaSubStep = 15u;
constexpr u8 kMyriaPartSlotCore = 2u;
constexpr u8 kMyriaPartSlotOverlay = 3u;
constexpr u8 kMyriaPhaseTierDesperation = 4u;
constexpr f64 kMyriaStatusWaveRatio = 0.75;
constexpr f64 kMyriaHolocaustRatio = 0.45;
constexpr f64 kMyriaDesperationRatio = 0.15;
constexpr u16 kAbilitySanctuary = 0x6Du;
constexpr u16 kAbilityHolocaust = 0x7Eu;
constexpr u16 kAbilityVenom = 0x7Du;
constexpr u8 kMyriaWorkStrike = 2u;
constexpr u8 kMyriaWorkCast = 3u;
constexpr u8 kMyriaWorkReact = 4u;
constexpr u8 kMyriaWorkVenom = 5u;
constexpr u8 kMyriaWorkHolocaust = 6u;
constexpr u8 kMyriaWorkSanctuary = 7u;
constexpr u8 kMyriaWorkHolocaustEnd = 8u;
constexpr i32 kMyriaPaletteR = 0xD0;
constexpr i32 kMyriaPaletteG = 0xA8;
constexpr i32 kMyriaPaletteB = 0xE0;

constexpr std::array<u8, kStepTable10> kMyriaLowerScripts{0u, 1u, 1u, 1u, 0u, 1u, 1u, 1u, 1u, 1u};
constexpr std::array<u8, kStepTable10> kMyriaUpperScripts{1u, 3u, 5u, 3u, 3u, 3u, 3u, 3u, 3u, 3u};
constexpr std::array<u8, kStepTable10> kMyriaCoreScripts{0u, 2u, 4u, 2u, 2u, 2u, 2u, 2u, 2u, 2u};
constexpr std::array<u8, kStepTable10> kMyriaHolocaustScripts{0u, 0u, 0u, 0u, 0u, 0u, 0u, 2u, 1u, 3u};

// Shared adult phase cadence steps (used via DispatchByteFrom).
void StepAdultStance(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 0u;
}
void StepAdultAttack(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 1u;
    ctx.last_sound_id = kEnemySeZero;
}
void StepAdultHeavy(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 2u;
    ctx.last_sound_id = kEnemySeOne;
    ctx.allow_signature = true;
}
void StepAdultFrenzy(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = kStepThree;
    ctx.last_sound_id = kEnemySeTwo;
    ctx.allow_signature = true;
    ctx.escalate_aoe = true;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kAdultPhaseSteps{{
    StepAdultStance,
    StepAdultAttack,
    StepAdultHeavy,
    StepAdultFrenzy,
}};

void ApplyAdultPhaseScript(const BossEncounter& program, BossState& ctx) {
    const usize idx = std::min<usize>(ctx.phase_tier > 0u ? static_cast<usize>(ctx.phase_tier - 1u) : 0u,
                                      kAdultPhaseSteps.size() - 1u);
    (void)bof3::DispatchByteFrom(kAdultPhaseSteps, 0u, idx, program, ctx);
}

// --- BOSS033 Guardian 7-step dive attack table (padded to 8) ---
void StepDiveInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x = 0;
    ctx.effect_pos_z = 0;
    ctx.work_timer = kGuardianAfterimages;
    ctx.parts[0].script_id = 2u;
    ctx.mode_step = 1u;
}

void StepDiveWindup(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = kGuardianScriptWindup;
    ctx.last_sound_id = kEnemySeTwo;
    ctx.mode_step = 2u;
}

void StepDiveAscend(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z += kGuardianAscendStep;
    if (ctx.effect_pos_z >= kGuardianAscendPeak) {
        ctx.parts[0].script_id = kGuardianScriptCharge;
        ctx.mode_step = kStepThree;
    }
}

void StepDiveCharge(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x += kGuardianChargeStep;
    if (ctx.work_timer > 0u) --ctx.work_timer;
    if (ctx.prim_emitter != nullptr) detail::EmitDiveAfterimage(ctx, *ctx.prim_emitter);
    if (ctx.effect_pos_x >= kGuardianChargeGoal) {
        ctx.parts[0].script_id = kGuardianScriptImpact;
        ctx.mode_step = kStepFour;
    }
}

void StepDiveReturnStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_vel_z = kGuardianArcStartVz;
    ctx.effect_accel_z = kGuardianArcGravity;
    ctx.mode_step = kStepFive;
}

void StepDiveReturnArc(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z = std::max(0, ctx.effect_pos_z + ctx.effect_vel_z);
    ctx.effect_vel_z += ctx.effect_accel_z;
    if (ctx.effect_vel_z <= -kGuardianArcStartVz) ctx.mode_step = kStepSix;
}

void StepDiveEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 0u;
    ctx.effect_pos_x = 0;
    ctx.effect_pos_z = 0;
    ctx.ClearFlag(BossFlag::DiveActive);
    ctx.mode_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable8> kGuardianDiveSteps{{
    StepDiveInit,
    StepDiveWindup,
    StepDiveAscend,
    StepDiveCharge,
    StepDiveReturnStart,
    StepDiveReturnArc,
    StepDiveEnd,
    nullptr,
}};

// --- BOSS034 Mikba 7-step spin defeat table (padded to 8) ---
void StepMikbaWaitAnim(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_timer = kMikbaFlashTicks;
    ctx.flash_threshold = kMikbaFlashTicks;
    ctx.SetFlag(BossFlag::MikbaDefeatSpinActive);
    ctx.defeat_sub_step = 1u;
}

void StepMikbaFlashDelay(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer == ctx.flash_threshold) {
        if (!ctx.HasFlag(BossFlag::MikbaSpinFlashPlayed)) {
            ctx.SetFlag(BossFlag::MikbaSpinFlashPlayed);
            ctx.last_sound_id = kEnemySeOne;
        }
        if (ctx.prim_emitter != nullptr) {
            (void)ctx.prim_emitter->AllocPaletteFade(ctx.boss_id, kMikbaFlashRgb, kMikbaFlashRgb, kMikbaFlashRgb, 1u);
        }
        ctx.flash_threshold = static_cast<u16>(ctx.flash_threshold >> 1u);
    } else if (ctx.work_timer > 0u) {
        --ctx.work_timer;
    }
    if (ctx.work_timer == 0u) ctx.defeat_sub_step = 2u;
}

void StepMikbaSpinStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.spin_width = kMikbaWeretiger.spin_start_width;
    ctx.spin_height = kMikbaWeretiger.spin_start_height;
    ctx.spin_angle = 0u;
    ctx.spin_timer = 1u;
    ctx.last_sound_id = kEnemySeTwo;
    if (ctx.prim_emitter != nullptr) detail::EmitSpinningSprite(ctx, *ctx.prim_emitter);
    ctx.defeat_sub_step = kStepThree;
}

void StepMikbaSpinTick(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.spin_angle = static_cast<u16>(ctx.spin_angle + ctx.spin_timer);
    if (ctx.spin_width > kMikbaWeretiger.spin_min_size) --ctx.spin_width;
    if (ctx.spin_height > kMikbaWeretiger.spin_min_size) --ctx.spin_height;
    if ((ctx.tick & kSpinTimerIncrementMask) != 0u) ++ctx.spin_timer;
    if (ctx.prim_emitter != nullptr) detail::EmitSpinningSprite(ctx, *ctx.prim_emitter);
    if (ctx.spin_timer >= kMikbaWeretiger.spin_end_timer) ctx.defeat_sub_step = kStepFour;
}

void StepMikbaHumanForm(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].scene_record = kMikbaWeretiger.human_form_scene_record;
    ctx.parts[0].mirror = true;
    ctx.parts[0].script_id = kMikbaHumanScriptId;
    ctx.defeat_sub_step = kStepFive;
}

void StepMikbaEndDefeat(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.prim_emitter != nullptr) ctx.prim_emitter->FreePaletteFadeByOwner(ctx.boss_id);
    ctx.defeat_sub_step = kStepSix;
}

void StepMikbaDefeatIdle(const BossEncounter& /*program*/, BossState& /*ctx*/) {}

constexpr std::array<detail::BossStepFn, kStepTable8> kMikbaSpinDefeatSteps{{
    StepMikbaWaitAnim,
    StepMikbaFlashDelay,
    StepMikbaSpinStart,
    StepMikbaSpinTick,
    StepMikbaHumanForm,
    StepMikbaEndDefeat,
    StepMikbaDefeatIdle,
    nullptr,
}};

// --- BOSS036 Angler 4-step lunge & retreat table ---
void StepAnglerLungeStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x = 0;
    ctx.parts[0].script_id = 2u;
    ctx.mode_step = 1u;
}

void StepAnglerLungeAdvance(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x += kAnglerLungeStep;
    if (ctx.effect_pos_x >= kAnglerLungeMax) {
        ctx.last_sound_id = kEnemySeZero;
        ctx.mode_step = 2u;
    }
}

void StepAnglerLungeRetreat(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_x -= kAnglerLungeStep;
    if (ctx.effect_pos_x <= 0) {
        ctx.effect_pos_x = 0;
        ctx.mode_step = kStepThree;
    }
}

void StepAnglerLungeEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 0u;
    ctx.ClearFlag(BossFlag::LungeActive);
    ctx.mode_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kAnglerLungeSteps{{
    StepAnglerLungeStart,
    StepAnglerLungeAdvance,
    StepAnglerLungeRetreat,
    StepAnglerLungeEnd,
}};

// --- BOSS051 Chimera 4-step strike overlay table ---
void StepChimeraStrikeInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_timer = kChimeraStrikeTimer;
    ctx.parts[0].script_id = 2u;
    if (ctx.part_count > 2u) ctx.parts[2].alive = true;
    ctx.sub_step = 1u;
}

void StepChimeraStrikeTick(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer == kChimeraStrikeTimer) ctx.last_sound_id = kEnemySeOne;
    if (ctx.work_timer > 0u) {
        --ctx.work_timer;
    } else {
        ctx.sub_step = 2u;
    }
}

void StepChimeraStrikeEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 0u;
    ctx.sub_step = kStepThree;
}

void StepChimeraStrikeReset(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.cast_overlay_active = false;
    ctx.sub_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kChimeraStrikeSteps{{
    StepChimeraStrikeInit,
    StepChimeraStrikeTick,
    StepChimeraStrikeEnd,
    StepChimeraStrikeReset,
}};

// --- BOSS054 Dragon Lord 10-step barrage + 3-step drop projectile ---
void StepDropProjInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z = kDragonLordDropStartZ;
    ctx.effect_vel_z = 0;
    ctx.effect_accel_z = kDragonLordDropGravity;
    if (ctx.part_count > 2u) ctx.parts[2].script_id = kDragonLordDropScript;
    ctx.sub_step = 1u;
}

void StepDropProjFall(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.effect_pos_z += ctx.effect_vel_z;
    ctx.effect_vel_z += ctx.effect_accel_z;
    if (ctx.effect_pos_z < kDragonLordDropFloorZ) ctx.sub_step = 2u;
}

void StepDropProjHit(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.bounce_count > 0u) --ctx.bounce_count;
    ctx.sub_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kDragonLordDropSteps{{
    StepDropProjInit,
    StepDropProjFall,
    StepDropProjHit,
    nullptr,
}};

void StepBarrageStart(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.parts[0].script_id = 2u;
    ctx.work_timer = kDragonLordSoundDelay;
    ctx.mode_step = 1u;
}

void StepBarrageSound(const BossEncounter& /*program*/, BossState& ctx) {
    if (ctx.work_timer > 0u) --ctx.work_timer;
    if (ctx.work_timer == 0u) {
        ctx.last_sound_id = kEnemySeOne;
        ctx.mode_step = 2u;
    }
}

void StepBarrageWindup(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.bounce_count = 0u;
    ctx.mode_step = kStepThree;
}

void StepBarrageSpawnDrop(const BossEncounter& /*program*/, BossState& ctx) {
    ++ctx.bounce_count;
    ctx.sub_step = 0u;
    ++ctx.mode_step;
}

void StepBarrageWaitHit(const BossEncounter& program, BossState& ctx) {
    if (ctx.bounce_count > 0u) {
        (void)bof3::DispatchByteFrom(kDragonLordDropSteps, 0u, ctx.sub_step, program, ctx);
        if (ctx.prim_emitter != nullptr) detail::EmitDropEffect(ctx, kDragonLordRecord, *ctx.prim_emitter);
    }
    if (ctx.bounce_count == 0u) ++ctx.mode_step;
}

void StepBarrageFinish(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.ClearFlag(BossFlag::BarrageActive);
    ctx.mode_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable10> kDragonLordBarrageSteps{{
    StepBarrageStart,
    StepBarrageSound,
    StepBarrageWindup,
    StepBarrageSpawnDrop,
    StepBarrageWaitHit,
    StepBarrageSpawnDrop,
    StepBarrageWaitHit,
    StepBarrageSpawnDrop,
    StepBarrageWaitHit,
    StepBarrageFinish,
}};

// --- BOSS055 Myria 3-step Holocaust overlay table ---
void StepMyriaHolocaustInit(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_index = kMyriaWorkHolocaust;
    ctx.sub_step = 1u;
}

void StepMyriaHolocaustWait(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_index = kMyriaWorkHolocaustEnd;
    ctx.sub_step = 2u;
}

void StepMyriaHolocaustEnd(const BossEncounter& /*program*/, BossState& ctx) {
    ctx.work_index = 0u;
    ctx.cast_overlay_active = false;
    ctx.sub_step = 0u;
}

constexpr std::array<detail::BossStepFn, kStepTable4> kMyriaHolocaustSteps{{
    StepMyriaHolocaustInit,
    StepMyriaHolocaustWait,
    StepMyriaHolocaustEnd,
    nullptr,
}};

void SyncMyriaPartScripts(BossState& ctx) noexcept {
    const usize wi = std::min<usize>(ctx.work_index, kStepTable10 - 1u);
    if (ctx.part_count > kMyriaPartSlotOverlay) {
        ctx.parts[0].script_id = kMyriaLowerScripts[wi];
        ctx.parts[1].script_id = kMyriaUpperScripts[wi];
        ctx.parts[kMyriaPartSlotCore].script_id = kMyriaCoreScripts[wi];
        ctx.parts[kMyriaPartSlotOverlay].script_id = kMyriaHolocaustScripts[wi];
    }
}

} // namespace

// --- BOSS029: Dolphin ---
void OnDolphinEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeZero;
}

void TickDolphin(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideDolphinEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                       u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kDolphinSubStep, false, 0u, true, kDolphinBgm);
}

// --- BOSS030: Gisshan + Scylla + Charybdis ---
void OnGisshanEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
}

void TickGisshan(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    if (ctx.part_count > 2u && !ctx.parts[1].alive && !ctx.parts[2].alive) {
        ctx.SetFlag(BossFlag::GisshanExposed);
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    }
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideGisshanEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                       u8 script_var0) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kGisshanSubStep, true, static_cast<u8>(script_var0 + 1u),
                                      true, kGisshanBgm);
}

// --- BOSS031: Garr (Angel Tower / Shrine) ---
void OnGarrShrineEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeTwo;
}

void TickGarrShrine(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.part_count > 1u) ctx.parts[1].alive = ctx.parts[0].alive && ctx.phase_tier >= 2u;
    if (!ctx.parts[0].alive) {
        ctx.parts[0].script_id = 1u;
        ctx.parts[0].mirror = true;
    }
}

BossEndingDecision DecideGarrContestEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                           u8 script_var0) {
    BossEndingDecision decision = DecideBossEnding(program, ctx, result_flags, script_var0);
    const bool won = (result_flags & BossRules::kBattleResultVictory) != 0u;
    decision.exit = BossEndingExit::ToArea;
    decision.set_sub_step = true;
    decision.sub_step = won ? kGarrShrineWinSubStep : 2u;
    decision.clear_keep_bgm = !won;
    return decision;
}

// --- BOSS032: Dragon Zombie ---
void OnDragonZombieEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                         u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeZero;
}

void TickDragonZombie(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        ctx.parts[0].script_id = 0u;
    } else {
        ApplyAdultPhaseScript(program, ctx);
    }
}

BossEndingDecision DecideDragonZombieEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                            u8 /*script_var0*/) {
    BossEndingDecision out = detail::BuildVictoryEnding(ctx, result_flags, true, kDragonZombieSubStep, false, 0u, true,
                                                        kDragonZombieBgm, true, false, true);
    if (out.exit == BossEndingExit::Victory) out.set_result_bit8 = true;
    return out;
}

// --- BOSS033: Guardian (7-step dive attack + 25% HP retreat flee) ---
void OnGuardianEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && !ctx.retreat_triggered && !ctx.HasFlag(BossFlag::DiveActive)) {
        ctx.SetFlag(BossFlag::DiveActive);
        ctx.mode_step = 0u;
    }
}

void TickGuardian(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.retreat_triggered) {
        ctx.ClearFlag(BossFlag::DiveActive);
        detail::StepRetreatFlee(program, ctx, kEnemySeZero);
    } else if (ctx.HasFlag(BossFlag::DiveActive) && ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kGuardianDiveSteps, 0u, ctx.mode_step, program, ctx);
    }
}

BossEndingDecision DecideGuardianEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    const u8 combined = static_cast<u8>(result_flags | ctx.battle_result);
    const u8 effective = (combined & kResultVictoryOrRetreatMask) != 0u ? BossRules::kBattleResultVictory : 0u;
    return detail::BuildVictoryEnding(ctx, effective, true, kGuardianSubStep, false, 0u);
}

// --- BOSS034: Mikba (Rei Weretiger hook + 7-step spin defeat + Sample 3) ---
void OnMikbaWeretigerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                           u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (ctx.encounter_variant == 1u) return;
    if (evt == BossEvent::RestartEnd) {
        if (!ctx.reload_party && !ctx.HasFlag(BossFlag::MikbaFirstTurnInserted) && !ctx.rei_low_hp) {
            ctx.SetFlag(BossFlag::MikbaFirstTurnInserted);
            ctx.inserted_first_turn = true;
            ctx.inserted_turn_slot = ctx.rei_party_slot;
        }
    } else if (evt == BossEvent::ActionStart) {
        if (!ctx.HasFlag(BossFlag::MikbaWeretigerGranted) && ctx.HasFlag(BossFlag::MikbaFirstTurnInserted) &&
            active_battler == ctx.rei_party_slot) {
            ctx.forced_ability = true;
            ctx.forced_ability_id = kMikbaWeretiger.weretiger_ability;
            ctx.SetFlag(BossFlag::MikbaWeretigerGranted);
            ctx.weretiger_granted = true;
        }
    }
}

void TickMikbaWeretiger(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive && ctx.encounter_variant == 0u) {
        (void)bof3::DispatchByteFrom(kMikbaSpinDefeatSteps, 0u, ctx.defeat_sub_step, program, ctx);
    }
}

BossEndingDecision DecideMikbaWeretigerEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                              u8 /*script_var0*/) {
    if (ctx.encounter_variant == 1u) {
        return detail::BuildVictoryEnding(ctx, result_flags, true, kSampleSubStep, false, 0u);
    }
    if ((result_flags & BossRules::kBattleResultVictory) != 0u && !ctx.HasFlag(BossFlag::MikbaWeretigerGranted)) {
        ctx.SetFlag(BossFlag::MikbaWeretigerGranted);
        ctx.weretiger_granted = true;
    }
    return detail::BuildVictoryEnding(ctx, result_flags, true, 1u, false, 0u, false, 0u, false, true, true);
}

// --- BOSS035: Gaist + Torch + Sample 9 ---
void OnGaistEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && active_battler > 0u) {
        ctx.target_selector = kGaistTargetSlot;
    } else if (evt == BossEvent::RestartBegin && !ctx.parts[0].alive) {
        ctx.SetFlag(BossFlag::GaistCoreDefeated);
        ctx.battle_result |= BossRules::kBattleResultVictory;
    }
}

void TickGaist(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        ctx.SetFlag(BossFlag::GaistCoreDefeated);
        ctx.battle_result |= BossRules::kBattleResultVictory;
        detail::SyncDependentParts(ctx, 0u);
    } else {
        ApplyAdultPhaseScript(program, ctx);
    }
}

BossEndingDecision DecideGaistEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    const u8 effective = static_cast<u8>(result_flags | ctx.battle_result);
    const u8 sub_step = ctx.encounter_variant == 1u ? kSampleSubStep : kGaistSubStep;
    return detail::BuildVictoryEnding(ctx, effective, true, sub_step, false, 0u);
}

// --- BOSS036: Angler (4-step lunge attack + cast overlay + Sample 5) ---
void OnAnglerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) {
        if (ability_id != 0u) {
            ctx.cast_overlay_active = true;
            ctx.sub_step = 0u;
        } else if (!ctx.HasFlag(BossFlag::LungeActive)) {
            ctx.SetFlag(BossFlag::LungeActive);
            ctx.mode_step = 0u;
        }
    }
}

void TickAngler(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (ctx.part_count >= 2u) ctx.parts[1].alive = ctx.parts[0].hp > 0;
    if (ctx.HasFlag(BossFlag::LungeActive) && ctx.parts[0].alive) {
        (void)bof3::DispatchByteFrom(kAnglerLungeSteps, 0u, ctx.mode_step, program, ctx);
    }
    detail::StepCastOverlayLifecycle(program, ctx, kEnemySeOne, 1u);
}

BossEndingDecision DecideAnglerEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                      u8 /*script_var0*/) {
    const u8 sub_step = ctx.encounter_variant == 1u ? kSampleSubStep : kAnglerSubStep;
    return detail::BuildVictoryEnding(ctx, result_flags, true, sub_step, false, 0u);
}

// --- BOSS037: Elder (Core + Left Arm + Right Arm) ---
void OnElderEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeOne;
}

void TickElder(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    ApplyAdultPhaseScript(program, ctx);
    if (ctx.part_count > 2u && (!ctx.parts[1].alive || !ctx.parts[2].alive)) ctx.escalate_aoe = true;
}

BossEndingDecision DecideElderEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kElderSubStep, false, 0u);
}

// --- BOSS038: Black Ship Ammonite (Camera center + Alt form + Sample 6) ---
void InitAmmonite(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.SetFlag(BossFlag::CameraCentered);
    ctx.target_selector = kTargetEnemySide;
}

void OnAmmoniteEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeTwo;
}

void TickAmmonite(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideAmmoniteEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    if (ctx.encounter_variant == 1u) {
        return detail::BuildVictoryEnding(ctx, result_flags, true, kSampleSubStep, false, 0u);
    }
    return detail::BuildVictoryEnding(ctx, result_flags, true, kAmmoniteSubStep, true, kAmmoniteVar0, true,
                                      kAmmoniteBgm, true);
}

// --- BOSS040: Huge Slug (and Sample 2) ---
void OnHugeSlugEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeZero;
}

void TickHugeSlug(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideHugeSlugEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    const u8 sub_step = ctx.encounter_variant == 1u ? kSampleSubStep : kHugeSlugSubStep;
    return detail::BuildVictoryEnding(ctx, result_flags, true, sub_step, false, 0u);
}

// --- BOSS042: Sample 4 / Berserker ---
void OnSampleFourEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeOne;
}

void TickSampleFour(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideSampleFourEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                          u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kSampleSubStep, false, 0u);
}

// --- BOSS049: Manmo (and Sample 7) ---
void OnManmoEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) ctx.last_sound_id = kEnemySeOne;
}

void TickManmo(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideManmoEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    const u8 sub_step = ctx.encounter_variant == 1u ? kSampleSubStep : kManmoSubStep;
    return detail::BuildVictoryEnding(ctx, result_flags, true, sub_step, false, 0u);
}

// --- BOSS050: Elder Archmage (Attack overlay) ---
void OnArchmageEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) {
        ctx.cast_overlay_active = true;
        ctx.sub_step = 0u;
    }
}

void TickArchmage(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    detail::StepCastOverlayLifecycle(program, ctx, kEnemySeFour, 2u);
    ApplyAdultPhaseScript(program, ctx);
}

BossEndingDecision DecideArchmageEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                        u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kArchmageSubStep, false, 0u, true, kArchmageBgm);
}

// --- BOSS051: Chimera (4-step strike overlay) ---
void OnChimeraEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) {
        ctx.cast_overlay_active = true;
        ctx.sub_step = 0u;
    }
}

void TickChimera(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    if (ctx.cast_overlay_active) {
        (void)bof3::DispatchByteFrom(kChimeraStrikeSteps, 0u, ctx.sub_step, program, ctx);
    }
}

BossEndingDecision DecideChimeraEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                       u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kChimeraSubStep, false, 0u);
}

// --- BOSS052: Teepo (Cast overlay + defeat script 3) ---
void OnTeepoEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart) {
        ctx.cast_overlay_active = true;
        ctx.sub_step = 0u;
    }
}

void TickTeepo(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        ctx.parts[0].script_id = kTeepoDefeatScript;
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    detail::StepCastOverlayLifecycle(program, ctx, kEnemySeThree, kTeepoCastScript);
}

BossEndingDecision DecideTeepoEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                     u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, true, kTeepoSubStep, false, 0u, false, 0u, false, false, true);
}

// --- BOSS054: Dragon Lord (10-step barrage + 3-drop falling projectile) ---
void OnDragonLordEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt == BossEvent::ActionStart && !ctx.HasFlag(BossFlag::BarrageActive)) {
        ctx.SetFlag(BossFlag::BarrageActive);
        ctx.mode_step = 0u;
    }
}

void TickDragonLord(const BossEncounter& program, BossState& ctx) {
    TickBoss(program, ctx);
    if (!ctx.parts[0].alive) {
        detail::SyncDependentParts(ctx, 0u);
        return;
    }
    if (ctx.HasFlag(BossFlag::BarrageActive)) {
        (void)bof3::DispatchByteFrom(kDragonLordBarrageSteps, 0u, ctx.mode_step, program, ctx);
    }
}

BossEndingDecision DecideDragonLordEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                          u8 /*script_var0*/) {
    return detail::BuildVictoryEnding(ctx, result_flags, false, 0u, true, kDragonLordVar0);
}

// --- BOSS055: Myria (Multi-layer sync + 4-phase escalation + Holocaust/Sanctuary/Venom overlays) ---
void InitMyriaFinal(const BossEncounter& program, BossState& ctx) {
    InitBoss(program, ctx);
    ctx.work_index = 0u;
    ctx.palette_anim_active = true;
    if (ctx.prim_emitter != nullptr) {
        (void)ctx.prim_emitter->AllocPaletteFade(ctx.boss_id, kMyriaPaletteR, kMyriaPaletteG, kMyriaPaletteB, 1u);
    }
    SyncMyriaPartScripts(ctx);
}

void OnMyriaFinalEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id) {
    OnBossEvent(program, ctx, evt, active_battler, ability_id);
    if (evt != BossEvent::ActionStart) return;
    if (ability_id == kAbilitySanctuary) {
        ctx.work_index = kMyriaWorkSanctuary;
        ctx.SetFlag(BossFlag::MyriaSanctuary);
    } else if (ability_id == kAbilityHolocaust) {
        ctx.work_index = kMyriaWorkHolocaust;
        ctx.cast_overlay_active = true;
        ctx.sub_step = 0u;
        ctx.SetFlag(BossFlag::MyriaHolocaust);
    } else if (ability_id == kAbilityVenom) {
        ctx.work_index = kMyriaWorkVenom;
        ctx.last_sound_id = kEnemySeTwo;
        ctx.SetFlag(BossFlag::MyriaStatusWave);
    } else if (ability_id != 0u) {
        ctx.work_index = kMyriaWorkCast;
        ctx.last_sound_id = kEnemySeTwo;
    } else if (active_battler == 0u) {
        ctx.work_index = kMyriaWorkReact;
    } else {
        ctx.work_index = kMyriaWorkStrike;
        ctx.last_sound_id = kEnemySeZero;
    }
    SyncMyriaPartScripts(ctx);
}

void TickMyriaFinal(const BossEncounter& program, BossState& ctx) {
    ++ctx.tick;

    const usize count = std::min<usize>(ctx.part_count, kMaxBossParts);
    for (usize i = 0u; i < count; ++i) {
        if (program.parts[i].targetable && ctx.parts[i].hp <= 0) {
            ctx.parts[i].hp = 0;
            ctx.parts[i].alive = false;
        }
    }

    const f64 ratio = BossHpRatio(program, ctx);
    const BossPhaseHint hint = BossRules::EvaluatePhaseHint(program.boss_id, ratio);
    ctx.phase_tier = hint.phase_tier;
    ctx.allow_signature = hint.allow_signature;
    ctx.escalate_aoe = hint.escalate_aoe;

    if (ratio > 0.0 && ratio <= kMyriaDesperationRatio) {
        ctx.phase_tier = kMyriaPhaseTierDesperation;
        ctx.SetFlag(BossFlag::MyriaDesperation | BossFlag::MyriaHolocaust | BossFlag::MyriaStatusWave |
                    BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kMyriaHolocaustRatio) {
        ctx.SetFlag(BossFlag::MyriaHolocaust | BossFlag::MyriaStatusWave | BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
        ctx.escalate_aoe = true;
    } else if (ratio <= kMyriaStatusWaveRatio) {
        ctx.SetFlag(BossFlag::MyriaStatusWave | BossFlag::MyriaSanctuary);
        ctx.allow_signature = true;
    } else {
        ctx.SetFlag(BossFlag::MyriaSanctuary);
    }

    if (ctx.cast_overlay_active) {
        (void)bof3::DispatchByteFrom(kMyriaHolocaustSteps, 0u, ctx.sub_step, program, ctx);
    }

    if (ctx.part_count > kMyriaPartSlotOverlay) {
        const bool core_alive = ctx.parts[kMyriaPartSlotCore].hp > 0;
        ctx.parts[0].alive = core_alive;
        ctx.parts[1].alive = core_alive;
        ctx.parts[kMyriaPartSlotOverlay].alive = core_alive && (ctx.phase_tier >= 2u || ctx.cast_overlay_active);
        if (!core_alive && ctx.palette_anim_active) {
            ctx.palette_anim_active = false;
            if (ctx.prim_emitter != nullptr) ctx.prim_emitter->FreePaletteFadeByOwner(ctx.boss_id);
        }
    }

    SyncMyriaPartScripts(ctx);
    if (ctx.prim_emitter != nullptr) {
        detail::EmitMyriaLayers(program, ctx, *ctx.prim_emitter);
        if (program.emits_overlay_prims) detail::EmitOverlayAccent(*ctx.prim_emitter);
    }
}

BossEndingDecision DecideMyriaFinalEnding(const BossEncounter& /*program*/, BossState& ctx, u8 result_flags,
                                          u8 /*script_var0*/) {
    ctx.battle_result = result_flags;
    if ((result_flags & BossRules::kBattleResultVictory) != 0u) {
        return BossEndingDecision{
            .exit = BossEndingExit::ToArea,
            .set_sub_step = true,
            .sub_step = kMyriaSubStep,
            .set_bgm = true,
            .bgm_id = 0u,
            .send_party_pose = true,
        };
    }
    return BossEndingDecision{.exit = BossEndingExit::Defeat};
}

} // namespace bof3::story::boss
