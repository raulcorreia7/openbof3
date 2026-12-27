// [bof3:story.scenario_runner] Unified data-driven scenario beat engine, ending credits, and NG+ carryover.

#include <bof3/story/scenarios/scenario.hpp>

#include <array>

namespace bof3::story {
namespace {

constexpr i32 kEffectOtZFront = 12;
constexpr i32 kEffectOtZMid = 24;
constexpr u32 kEffectLayerFront = 3u;
constexpr u32 kEffectLayerUi = 4u;
constexpr u8 kBrightColor = 0xE0u;
constexpr f32 kCreditsOriginX = 16.0f;
constexpr f32 kCreditsGlyphSize = 16.0f;
constexpr u64 kCreditsFontTextureId = 0x43524544u;
constexpr u32 kAreaDaunaMineEntrance = 23u;
constexpr u16 kNgPlusSpawnX = 10u;
constexpr u16 kNgPlusSpawnY = 10u;

void StartBeatEffects(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.palette_id != kBeatNoPalette) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::SetCellPalette,
            .area_id = beat.trigger_area,
            .param_a = beat.trigger_x,
            .param_b = beat.trigger_y,
            .param_c = beat.palette_id,
        });
        if (host.prim_emitter != nullptr) {
            host.prim_emitter->CellSetPalette(beat.trigger_x, beat.trigger_y, static_cast<u16>(beat.palette_id));
        }
    }
    if (beat.se_id != kBeatNoSe) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlaySe, .param_a = beat.se_id});
    }
    if (beat.shake_camera) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::ShakeCamera, .param_a = 1u});
    }
    if (beat.message_id != kBeatNoMessage) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::RequestMessage,
            .area_id = beat.trigger_area,
            .param_a = beat.message_id,
        });
    }
    if (beat.battle_id != kBeatNoBattle) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::StartBattle,
            .area_id = beat.trigger_area,
            .param_a = beat.battle_id,
        });
    }
}

void CompleteBeat(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.completion_flag != 0u) {
        host.SetFlag(beat.completion_flag, true);
    }
    if (beat.secondary_flag != 0u) {
        host.SetFlag(beat.secondary_flag, true);
    }
    if (beat.party_preset != kBeatNoPartyPreset) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = beat.party_preset});
    }
    if (beat.fade_out) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::FadeOut});
    }
    if (beat.xa_id != kBeatNoXa) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::StartXa, .param_a = beat.xa_id});
    }
    if (beat.warp_area != kBeatNoWarp) {
        host.Emit(ScenarioAction{
            .kind = ScenarioAction::Kind::WarpArea,
            .area_id = beat.warp_area,
            .param_a = beat.warp_x,
            .param_b = beat.warp_y,
        });
    }
    if (beat.advance_scenario != kBeatNoAdvance) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = beat.advance_scenario});
    }
    host.state.script_active = false;
    host.state.step = 0u;
    host.state.sub_step = 0u;
}

} // namespace

void InitScenarioBase(ScenarioHost& host, u32 scenario_id, u32 bgm_id, u32 party_preset) {
    host.state.scenario_id = static_cast<u8>(scenario_id);
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    if (party_preset != kBeatNoPartyPreset) {
        host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetupParty, .param_a = party_preset});
    }
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::PlayBgm, .param_a = bgm_id});
}

void InitScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table) {
    InitScenarioBase(host, table.scenario_id, table.bgm_id, table.initial_party_preset);
}

void DispatchScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u8 step) {
    for (const auto& beat : table.beats) {
        if (beat.step != step) continue;
        if (host.state.sub_step == 0u) {
            StartBeatEffects(host, beat);
            host.state.sub_step = 1u;
            if (beat.battle_id == kBeatNoBattle && beat.message_id == kBeatNoMessage) {
                CompleteBeat(host, beat);
            }
        } else {
            const bool waiting = (beat.battle_id != kBeatNoBattle && host.state.battle_busy) ||
                                 (beat.message_id != kBeatNoMessage && host.state.message_busy);
            if (!waiting) {
                CompleteBeat(host, beat);
            }
        }
        return;
    }
}

i32 ProbeScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u16 x, u16 y) {
    for (usize i = 0u; i < table.beats.size(); ++i) {
        const auto& beat = table.beats[i];
        const bool area_match = host.state.area_id == beat.trigger_area || host.state.area_id == beat.alt_trigger_area;
        const bool flag_open = beat.completion_flag == 0u || !host.TestFlag(beat.completion_flag);
        if (area_match && flag_open && x == beat.trigger_x && y == beat.trigger_y) {
            host.state.step = beat.step;
            host.state.sub_step = 0u;
            host.state.script_active = true;
            return static_cast<i32>(i);
        }
    }
    return -1;
}

void FrameScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        DispatchScenarioTable(host, table, host.state.step);
    }
}

void EmitScenarioEffectQuad(PsxPrimEmitter* emitter, const ScenarioEffectQuad& spec) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {spec.x0, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
    }};
    emitter->EmitPolyG4(quad, kEffectOtZFront, kEffectLayerFront, true, spec.abr, true);
}

void EmitScenarioSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {cx, cy - radius, 0.0f}, .r = kBrightColor, .g = kBrightColor, .b = kPsxGouraudNeutral},
        {.position = {cx + radius, cy + radius, 0.0f}, .r = kPsxGouraudNeutral, .g = kBrightColor, .b = kBrightColor},
        {.position = {cx - radius, cy + radius, 0.0f}, .r = kBrightColor, .g = kPsxGouraudNeutral, .b = kBrightColor},
    }};
    emitter->EmitPolyG3(tri, kEffectOtZMid, kEffectLayerFront, true, PsxAbrMode::Additive, true);
}

bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter) {
    if (credits.finished) return true;
    ++credits.frames_elapsed;
    if (emitter != nullptr) {
        for (u32 row = 0u; row < kCreditsVisibleRows; ++row) {
            if (credits.line_index + row < credits.total_lines) {
                const f32 y = static_cast<f32>(row * kCreditsLineHeightPx) - static_cast<f32>(credits.scroll_px);
                emitter->EmitSprt({kCreditsOriginX, y, 0.0f}, {kCreditsGlyphSize, kCreditsGlyphSize}, {0.0f, 0.0f},
                                  {1.0f, 1.0f}, kCreditsFontTextureId, kEffectOtZFront, kEffectLayerUi);
            }
        }
    }
    if (credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    if (++credits.scroll_px >= kCreditsLineHeightPx) {
        credits.scroll_px = 0u;
        if (++credits.line_index >= credits.total_lines) {
            credits.finished = true;
            return true;
        }
    }
    return false;
}

NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover) {
    NewGamePlusResult result{};
    result.start_scenario_id = kScenarioIdDaunaMine;
    result.start_area_id = kAreaDaunaMineEntrance;
    result.clear_count = carryover.clear_count + 1u;
    result.zenny = carryover.carry_zenny ? carryover.zenny : 0u;
    result.unlocked_gene_mask = carryover.carry_genes ? carryover.unlocked_gene_mask : 0u;
    result.unlocked_master_mask = carryover.carry_masters ? carryover.unlocked_master_mask : 0u;
    result.clear_flag_set = true;

    host.SetFlag(kFlagClearSaveComplete, true);
    host.SetFlag(kFlagNewGamePlusArmed, true);

    constexpr std::array<u32, 9u> kStoryResetFlags{{
        kFlagAdultZombieDragonCleared,
        kFlagAdultReiReunited,
        kFlagAdultGarrTempleCleared,
        kFlagHiddenFactoryCleared,
        kFlagGaistDefeated,
        kFlagShisuDishServed,
        kFlagAmmoniteDefeated,
        kFlagDesertCrossed,
        kFlagMyriaFinalDefeated,
    }};
    for (u32 f = kClearSaveResetFlagFirst; f < kClearSaveResetFlagEnd; ++f) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    for (const u32 f : kStoryResetFlags) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    host.Emit(ScenarioAction{
        .kind = ScenarioAction::Kind::WarpArea,
        .area_id = result.start_area_id,
        .param_a = kNgPlusSpawnX,
        .param_b = kNgPlusSpawnY,
    });
    host.Emit(ScenarioAction{.kind = ScenarioAction::Kind::AdvanceScenario, .param_a = result.start_scenario_id});
    return result;
}

void RegisterAllScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry) {
    RegisterAct1ScenarioPrograms(registry);
    RegisterChildhoodScenarios(registry);
    RegisterAdultScenarios(registry);
}

} // namespace bof3::story
