#pragma once

// [bof3:scena.adult_internal] Source: SCENA08..SCENA19 (emi/scenario/scena08..19/00 :: EffectQuadSpec)
#include <bof3/story/adult/scena_adult.hpp>

namespace bof3::story::internal {

inline constexpr u32 kPartyPresetAdultCore = 8u;
inline constexpr u32 kPartyPresetYoungRyuTeepoRei = 1u;

inline constexpr i32 kEffectOtZFront = 12;
inline constexpr i32 kEffectOtZMid = 24;
inline constexpr u32 kEffectLayerFront = 3u;
inline constexpr u32 kEffectLayerUi = 4u;

inline constexpr u8 kStepThree = 3u;
inline constexpr u8 kStepFour = 4u;
inline constexpr u8 kStepFive = 5u;
inline constexpr u8 kStepMax = 4u;

inline constexpr f32 kScreenWidthPx = 320.0f;
inline constexpr f32 kTopBarHeightPx = 24.0f;
inline constexpr f32 kCreditsOriginX = 16.0f;
inline constexpr f32 kCreditsGlyphSize = 16.0f;
inline constexpr f32 kEmblemSize = 64.0f;
inline constexpr f32 kEmblemPosX = 128.0f;
inline constexpr f32 kEmblemPosY = 88.0f;
inline constexpr u8 kDimColor = 0x40u;
inline constexpr u8 kBrightColor = 0xE0u;

struct EffectQuadSpec {
    f32 x0 = 0.0f;
    f32 y0 = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    PsxAbrMode abr = PsxAbrMode::HalfAlpha;
};

void InitAdultScenarioBase(ScenarioHost& host, u32 scenario_id, u32 bgm_id, u32 party_preset);
void EmitAdultEffectQuad(PsxPrimEmitter* emitter, const EffectQuadSpec& spec);
void EmitAdultSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius);

inline void FinishStep(ScenarioState& st) noexcept {
    st.script_active = false;
    st.step = 0u;
    st.sub_step = 0u;
}

inline void ActivateStep(ScenarioState& st, u8 step) noexcept {
    st.step = step;
    st.sub_step = 0u;
    st.script_active = true;
}

inline void EmitBattle(ScenarioHost& host, u32 area_id, u32 encounter_id) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::StartBattle, .area_id = area_id, .param_a = encounter_id});
}

inline void EmitWarp(ScenarioHost& host, u32 area_id, u32 x, u32 y) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::WarpArea, .area_id = area_id, .param_a = x, .param_b = y});
}

inline void EmitAdvance(ScenarioHost& host, u32 next_scenario) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = next_scenario});
}

inline void EmitMsg(ScenarioHost& host, u32 area_id, u32 msg_id) {
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::RequestMessage, .area_id = area_id, .param_a = msg_id});
}

inline void StepBattleFlag(ScenarioHost& host, u32 area_id, u32 encounter_id, u32 flag_id) {
    auto& st = host.state;
    if (st.sub_step == 0u) {
        EmitBattle(host, area_id, encounter_id);
        st.sub_step = 1u;
    } else if (!st.battle_busy) {
        host.SetFlag(flag_id, true);
        FinishStep(st);
    }
}

template <void (*Dispatch)(ScenarioHost&, u8)> void AdultFrame(ScenarioHost& host) {
    ++host.state.frame_count;
    if (host.state.step != 0u) Dispatch(host, host.state.step);
}

} // namespace bof3::story::internal
