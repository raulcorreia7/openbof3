#include <bof3/domain/bmagic/buff_spike_mesh.hpp>
#include <bof3/domain/bmagic/evil_eye_spark.hpp>
#include <bof3/domain/bmagic/vitalize_pool.hpp>

#include <cstring>

namespace {

using bof3::domain::StepCallback;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kScratchpadSelfOffset = 0x48u;
constexpr bof3::usize kBattlerParamTimerOffset = 0x0Bu;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u8 Battle_SlotIsBlocked(bof3::u32 slot);
void Battle_ProjectRange__emi_battle_battle_15(void);
bof3::i32 PsxBackend_Rand(void);
void Effect_Reset__emi_battle_battle_03(void);
void SetDrawMode(void* prim, bof3::i32 dfe, bof3::i32 dtd, bof3::i32 tpage, void* tw);
void SetPolyFT4(void* prim);
void SetPolyG3(void* prim);
void SetSemiTrans(void* prim, bof3::i32 abe);
void Area_CellAddPrim(bof3::i32 x, bof3::i32 y, bof3::i32 offset, bof3::i32 size);
void Battle_CellAddPrims__emi_battle_battle_15(bof3::i32 x, bof3::i32 y, const bof3::i32* values, void* base,
                                               bof3::i32 count, bof3::i32 stride, bof3::i32 offset);
bof3::i32 RotAverage3(void* v0, void* v1, void* v2, bof3::i32* x0, bof3::i32* x1, bof3::i32* x2, bof3::i32* depth,
                      bof3::i32* flag);
bof3::u16 GetTPage(bof3::i32 tp, bof3::i32 abr, bof3::i32 x, bof3::i32 y);
bof3::u16 GetClut(bof3::i32 x, bof3::i32 y);
bof3::i32 rcos(bof3::i32 angle);
bof3::i32 rsin(bof3::i32 angle);

void BMagic_FireSparkPlace__emi_bmagic_magic053_03(void);
void BMagic_LavaburstSparkExpand(void);
void BMagic_LavaburstSparkFade(void);

void BMagic_SuperComboInit(void);
void BMagic_SuperComboShowReady(void);
void BMagic_SuperComboShowGo(void);
void BMagic_SuperComboPickButton(void);
void BMagic_SuperComboReadButton(void);
void BMagic_SuperComboWaitResult(void);
void BMagic_SuperComboShowHitCount(void);
void BMagic_SuperComboStartAttack(void);
void BMagic_SuperComboEndAttack(void);
void BMagic_SuperComboEnd(void);

void BMagic_SimoonGlowPlace(void);
void BMagic_SimoonGlowGrow(void);
void BMagic_SimoonGlowRise(void);
void BMagic_SimoonGlowEnd(void);
void BMagic_SimoonShadowPlace(void);
void BMagic_SimoonShadowGrow(void);
void Effect_HoldShadowStep__emi_bmagic_magic103_03(void);
void Effect_CountDownTimerCapped__emi_bmagic_magic103_03(void);

void BMagic_AccessionRayStart(void);
void BMagic_AccessionRayGrow(void);
void BMagic_AccessionRayFade(void);
void BMagic_AccessionBandStart(void);
void BMagic_AccessionBandGrow(void);
void Effect_Wait__emi_bmagic_magic151_03(void);
void Effect_CountDownByTwoAndEnd__emi_bmagic_magic151_03(void);
void BMagic_AccessionGlowStart(void);
void BMagic_AccessionGlowGrow(void);
void Effect_RiseUntilTimerZero__emi_bmagic_magic151_03(void);

void BMagic_NotingQuadUpdate__emi_bmagic_magic145_03(void);
void BMagic_HowlingChildUpdate(void);
void BMagic_FireblastTargetUpdate(void);
void BMagic_WallOfFireTargetUpdate(void);
void BMagic_WhelpBreathStreamUpdate(void);
void BMagic_UpdateStep__emi_bmagic_magic120_03(void);
void BMagic_CombustionActorUpdate(void);
void BMagic_CombustionShadowUpdate(void);
void BMagic_CombustionSparkUpdate(void);
void BMagic_CombustionWaveUpdate(void);

extern bof3::u8 g_BMagicVitalizeSparkles[];
extern bof3::u8* g_BMagicVitalizeSparkle;
extern bof3::u8 g_BattleEnemyBattlers[];
extern bof3::u8 g_Game[];
extern bof3::u8* g_BattleEffectBattler__emi_battle_battle_03;
extern const StepCallback g_BMagicEvilEyeSparkStepHandlers[];
extern bof3::u8* g_GfxPrimCursor;
extern const bof3::u8 g_BMagicSteroidsOuterColors[];
extern const bof3::u8 g_BMagicSteroidsInnerColors[];
} // extern "C"

bof3::u8* get_scratch() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u8* get_self() noexcept {
    bof3::u8* self = nullptr;
    std::memcpy(static_cast<void*>(&self), static_cast<const void*>(get_scratch() + kScratchpadSelfOffset),
                sizeof(self));
    return self;
}

void dec_effect_battler_timer() noexcept {
    bof3::u8* const battler = g_BattleEffectBattler__emi_battle_battle_03;
    battler[kBattlerParamTimerOffset] = static_cast<bof3::u8>(battler[kBattlerParamTimerOffset] - 1u);
}

bof3::domain::bmagic::EvilEyeOps evil_eye_ops() noexcept {
    return bof3::domain::bmagic::EvilEyeOps{
        .get_self = &get_self,
        .cursor = &g_GfxPrimCursor,
        .get_scratch = &get_scratch,
        .step_handlers = g_BMagicEvilEyeSparkStepHandlers,
        .project_range = &Battle_ProjectRange__emi_battle_battle_15,
        .rand_fn = &PsxBackend_Rand,
        .dec_battler_timer = &dec_effect_battler_timer,
        .effect_reset = &Effect_Reset__emi_battle_battle_03,
        .set_draw_mode = &SetDrawMode,
        .set_poly_ft4 = &SetPolyFT4,
        .set_semi_trans = &SetSemiTrans,
        .cell_add_prim = &Area_CellAddPrim,
        .get_tpage = &GetTPage,
        .get_clut = &GetClut,
        .rcos_fn = &rcos,
        .rsin_fn = &rsin,
    };
}

} // namespace

extern "C" {

extern const StepCallback g_BMagicLavaburstSparkStepHandlers[3] = {
    &BMagic_FireSparkPlace__emi_bmagic_magic053_03,
    &BMagic_LavaburstSparkExpand,
    &BMagic_LavaburstSparkFade,
};

extern const StepCallback g_BMagicSuperComboModeHandlers[10] = {
    &BMagic_SuperComboInit,         &BMagic_SuperComboShowReady,   &BMagic_SuperComboShowGo,
    &BMagic_SuperComboPickButton,   &BMagic_SuperComboReadButton,  &BMagic_SuperComboWaitResult,
    &BMagic_SuperComboShowHitCount, &BMagic_SuperComboStartAttack, &BMagic_SuperComboEndAttack,
    &BMagic_SuperComboEnd,
};

extern const StepCallback g_BMagicSimoonGlowStepHandlers[4] = {
    &BMagic_SimoonGlowPlace,
    &BMagic_SimoonGlowGrow,
    &BMagic_SimoonGlowRise,
    &BMagic_SimoonGlowEnd,
};

extern const StepCallback g_BMagicSimoonShadowStepHandlers[4] = {
    &BMagic_SimoonShadowPlace,
    &BMagic_SimoonShadowGrow,
    &Effect_HoldShadowStep__emi_bmagic_magic103_03,
    &Effect_CountDownTimerCapped__emi_bmagic_magic103_03,
};

extern const StepCallback g_BMagicAccessionRayStepHandlers[3] = {
    &BMagic_AccessionRayStart,
    &BMagic_AccessionRayGrow,
    &BMagic_AccessionRayFade,
};

extern const StepCallback g_BMagicAccessionBandStepHandlers[4] = {
    &BMagic_AccessionBandStart,
    &BMagic_AccessionBandGrow,
    &Effect_Wait__emi_bmagic_magic151_03,
    &Effect_CountDownByTwoAndEnd__emi_bmagic_magic151_03,
};

extern const StepCallback g_BMagicAccessionGlowStepHandlers[3] = {
    &BMagic_AccessionGlowStart,
    &BMagic_AccessionGlowGrow,
    &Effect_RiseUntilTimerZero__emi_bmagic_magic151_03,
};

extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic145_03[1] = {
    &BMagic_NotingQuadUpdate__emi_bmagic_magic145_03,
};
extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic054_03[1] = {&BMagic_HowlingChildUpdate};
extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic092_03[1] = {&BMagic_FireblastTargetUpdate};
extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic144_03[1] = {&BMagic_WallOfFireTargetUpdate};
extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic120_03[2] = {
    &BMagic_WhelpBreathStreamUpdate,
    &BMagic_UpdateStep__emi_bmagic_magic120_03,
};
extern const StepCallback g_BMagicEffectModeHandlers__emi_bmagic_magic222_03[4] = {
    &BMagic_CombustionActorUpdate,
    &BMagic_CombustionShadowUpdate,
    &BMagic_CombustionSparkUpdate,
    &BMagic_CombustionWaveUpdate,
};

bof3::u32 BMagic_AllocEffect__emi_bmagic_magic073_03(void) {
    return bof3::domain::bmagic::alloc_vitalize_effect(g_BMagicVitalizeSparkles);
}

void BMagic_VitalizeEffectClear(void) {
    bof3::domain::bmagic::clear_vitalize_orbit_header(g_BMagicVitalizeSparkle);
}

bof3::u8 BMagic_VitalizeCountBusy(void) {
    return bof3::domain::bmagic::count_vitalize_busy(g_BattleEnemyBattlers, g_Game, &Battle_SlotIsBlocked);
}

void BMagic_EvilEyeSparkUpdate(void) {
    bof3::domain::bmagic::update_evil_eye_spark(evil_eye_ops());
}

void BMagic_EvilEyeSparkStart(void) {
    bof3::domain::bmagic::start_evil_eye_spark(evil_eye_ops());
}

void BMagic_EvilEyeSparkGrow(void) {
    bof3::domain::bmagic::grow_evil_eye_spark(evil_eye_ops());
}

void BMagic_EvilEyeSparkFade(void) {
    bof3::domain::bmagic::fade_evil_eye_spark(evil_eye_ops());
}

void BMagic_BuffSpikeDraw__emi_bmagic_magic082_03(void) {
    const bof3::domain::bmagic::BuffSpikeDrawOps ops{
        .get_self = &get_self,
        .cursor = &g_GfxPrimCursor,
        .get_scratch = &get_scratch,
        .outer_colors = g_BMagicSteroidsOuterColors,
        .inner_colors = g_BMagicSteroidsInnerColors,
        .set_draw_mode = &SetDrawMode,
        .set_poly_g3 = &SetPolyG3,
        .set_semi_trans = &SetSemiTrans,
        .cell_add_prim = &Area_CellAddPrim,
        .cell_add_prims = &Battle_CellAddPrims__emi_battle_battle_15,
        .rot_average_3 = &RotAverage3,
        .get_tpage = &GetTPage,
        .rcos_fn = &rcos,
        .rsin_fn = &rsin,
    };
    bof3::domain::bmagic::draw_buff_spikes(ops);
}

} // extern "C"
