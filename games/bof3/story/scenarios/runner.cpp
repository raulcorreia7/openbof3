// [bof3:story.scenario_runner] Data-driven scenario beat engine, ending credits, and NG+ carryover.
// Source: bof3-decomp src/overlays/scenario/scena00/00/ .. scena19/00/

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

void StartBeatEffects(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.bgm_on_enter != Bgm::None) {
        host.PlayBgm(beat.bgm_on_enter);
    }
    if (beat.palette_id != 0u) {
        host.PaintCell(beat.trigger_area, beat.trigger, beat.palette_id);
    }
    if (beat.scene_effect_kind != 0u) {
        EmitSceneEffectPreview(static_cast<SceneEffectKind>(beat.scene_effect_kind), host.prim_emitter,
                               static_cast<f32>(beat.trigger.x), static_cast<f32>(beat.trigger.y),
                               host.state.frame_count);
    }
    if (beat.sfx != Sfx::None) {
        host.PlaySfx(beat.sfx);
    }
    if (beat.sfx_raw_id != 0u) {
        host.PlaySfx(beat.sfx_raw_id);
    }
    if (beat.shake_camera) {
        host.ShakeCamera();
    }
    if (beat.message_id != 0u) {
        host.ShowMessage(beat.trigger_area, beat.message_id);
    }
    if (beat.battle != Encounter::None) {
        host.StartBattle(beat.trigger_area, beat.battle);
    }
}

void CompleteBeat(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.completion_flag != StoryFlag::None) {
        host.Flag(beat.completion_flag);
    }
    if (beat.secondary_flag != StoryFlag::None) {
        host.Flag(beat.secondary_flag);
    }
    if (beat.party_preset != PartyPreset::None) {
        host.SetParty(beat.party_preset);
    }
    if (beat.bgm_on_complete != Bgm::None) {
        host.PlayBgm(beat.bgm_on_complete);
    }
    if (beat.fade_out) {
        host.FadeOut();
    }
    if (beat.xa_id != 0u) {
        host.PlayVoice(beat.xa_id);
    }
    if (beat.warp_area != Area::None) {
        host.WarpTo(beat.warp_area, beat.warp);
    }
    if (beat.advance_to != Chapter::None) {
        host.AdvanceTo(beat.advance_to);
    }
    host.FinishStep();
}

} // namespace

void InitChapter(ScenarioHost& host, Chapter chapter, Bgm bgm, PartyPreset party) {
    host.state.scenario_id = static_cast<u8>(Id(chapter));
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    if (party != PartyPreset::None) {
        host.SetParty(party);
    }
    host.PlayBgm(bgm);
}

void InitScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table) {
    InitChapter(host, table.chapter, table.bgm, table.initial_party);
}

void DispatchScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u8 step) {
    for (const auto& beat : table.beats) {
        if (beat.step != step) continue;
        if (host.state.sub_step == 0u) {
            StartBeatEffects(host, beat);
            host.state.sub_step = 1u;
            if (beat.battle == Encounter::None && beat.message_id == 0u) {
                CompleteBeat(host, beat);
            }
        } else {
            const bool waiting = (beat.battle != Encounter::None && host.state.battle_busy) ||
                                 (beat.message_id != 0u && host.state.message_busy);
            if (!waiting) {
                CompleteBeat(host, beat);
            }
        }
        return;
    }
}

i32 ProbeScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u16 x, u16 y) {
    const Cell pos{x, y};
    for (usize i = 0u; i < table.beats.size(); ++i) {
        const auto& beat = table.beats[i];
        const bool area_match =
            host.state.area_id == Id(beat.trigger_area) ||
            (beat.alt_trigger_area != Area::None && host.state.area_id == Id(beat.alt_trigger_area));
        const bool flag_open = beat.completion_flag == StoryFlag::None || !host.HasFlag(beat.completion_flag);
        if (area_match && flag_open && pos == beat.trigger) {
            host.EnterStep(beat.step);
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

void ScenarioProgram::Init(ScenarioHost& host) const {
    host.program = this;
    if (on_init != nullptr) {
        on_init(host);
        return;
    }
    InitChapter(host, static_cast<Chapter>(scenario_id), initial_bgm, initial_party);
}

void ScenarioProgram::Tick(ScenarioHost& host) const {
    host.program = this;
    if (on_frame != nullptr) {
        on_frame(host);
        return;
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    FrameScenarioTable(host, table);
}

i32 ScenarioProgram::Probe(ScenarioHost& host, u16 x, u16 y) const {
    host.program = this;
    if (probe_position != nullptr) {
        return probe_position(host, x, y);
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    return ProbeScenarioTable(host, table, x, y);
}

void ScenarioProgram::Dispatch(ScenarioHost& host, u8 step) const {
    host.program = this;
    if (dispatch_state != nullptr) {
        dispatch_state(host, step);
        return;
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    DispatchScenarioTable(host, table, step);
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
        for (u32 row = 0u; row < kCreditsLayout.visible_rows; ++row) {
            if (credits.line_index + row < credits.total_lines) {
                const f32 y =
                    static_cast<f32>(row * kCreditsLayout.line_height_px) - static_cast<f32>(credits.scroll_px);
                emitter->EmitSprt({kCreditsOriginX, y, 0.0f}, {kCreditsGlyphSize, kCreditsGlyphSize}, {0.0f, 0.0f},
                                  {1.0f, 1.0f}, kCreditsFontTextureId, kEffectOtZFront, kEffectLayerUi);
            }
        }
    }
    if (credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    if (++credits.scroll_px >= kCreditsLayout.line_height_px) {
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
    result.start_scenario_id = Id(Chapter::DaunaMine);
    result.start_area_id = Id(Area::DaunaMineEntrance);
    result.clear_count = carryover.clear_count + 1u;
    result.zenny = carryover.carry_zenny ? carryover.zenny : 0u;
    result.unlocked_gene_mask = carryover.carry_genes ? carryover.unlocked_gene_mask : 0u;
    result.unlocked_master_mask = carryover.carry_masters ? carryover.unlocked_master_mask : 0u;
    result.clear_flag_set = true;

    host.Flag(StoryFlag::ClearSaveComplete).Flag(StoryFlag::NewGamePlusArmed);

    constexpr std::array<StoryFlag, 9u> kStoryResetFlags{{
        StoryFlag::AdultZombieDragonCleared,
        StoryFlag::AdultReiReunited,
        StoryFlag::AdultGarrTempleCleared,
        StoryFlag::HiddenFactoryCleared,
        StoryFlag::GaistDefeated,
        StoryFlag::ShisuDishServed,
        StoryFlag::AmmoniteDefeated,
        StoryFlag::DesertCrossed,
        StoryFlag::MyriaFinalDefeated,
    }};
    for (u32 f = kClearSave.reset_flag_first; f < kClearSave.reset_flag_end; ++f) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    for (const StoryFlag flag : kStoryResetFlags) {
        host.Flag(flag, false);
        result.cleared_flags.push_back(Id(flag));
    }
    host.WarpTo(kLocations.dauna_mine_entrance).AdvanceTo(Chapter::DaunaMine);
    return result;
}

void RegisterAllScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry) {
    RegisterAct1ScenarioPrograms(registry);
    RegisterChildhoodScenarios(registry);
    RegisterAdultScenarios(registry);
}

} // namespace bof3::story
