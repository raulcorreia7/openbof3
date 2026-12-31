#include <bof3/sim/field/scenario_sequencer.hpp>

#include <cmath>
#include <format>

namespace bof3::sim_field {
namespace {

constexpr std::array<ChapterSpec, kChapterCount> kChapterSpecs{{
    {ChapterId::NewGame, "SCENA00", StoryAct::Childhood, 4u, 24u, 7u, 1u, 87u, 4u, 7u, 0u, {9u, 0xFFu, 0xFFu}},
    {ChapterId::CedarWoods, "SCENA01", StoryAct::Childhood, 9u, 14u, 20u, 2u, 54u, 80u, 0u, 1u, {0u, 3u, 4u}},
    {ChapterId::McNeilManor, "SCENA02", StoryAct::Childhood, 15u, 28u, 31u, 3u, 16u, 16u, 5u, 2u, {0u, 3u, 4u}},
    {ChapterId::Wyndia, "SCENA03", StoryAct::Childhood, 99u, 39u, 16u, 4u, 18u, 22u, 5u, 3u, {0u, 1u, 0xFFu}},
    {ChapterId::MomoTower, "SCENA04", StoryAct::Childhood, 42u, 48u, 12u, 5u, 14u, 14u, 5u, 4u, {0u, 1u, 5u}},
    {ChapterId::Contest, "SCENA05", StoryAct::Childhood, 49u, 45u, 0x3Eu, 6u, 20u, 20u, 5u, 5u, {0u, 1u, 2u}},
    {ChapterId::Rhapala, "SCENA06", StoryAct::Childhood, 67u, 76u, 0x3Fu, 7u, 16u, 16u, 5u, 6u, {0u, 1u, 2u}},
    {ChapterId::AngelTower, "SCENA07", StoryAct::Childhood, 74u, 85u, 0x3Fu, 8u, 144u, 85u, 3u, 7u, {0u, 1u, 2u}},
    {ChapterId::AdultDauna, "SCENA08", StoryAct::Adult, 32u, 108u, 0x20u, 9u, 20u, 20u, 5u, 8u, {7u, 2u, 0xFFu}},
    {ChapterId::HiddenFactory, "SCENA09", StoryAct::Adult, 100u, 119u, 0x20u, 10u, 20u, 20u, 5u, 9u, {7u, 8u, 5u}},
    {ChapterId::JunkTown, "SCENA10", StoryAct::Adult, 58u, 128u, 0x1Au, 11u, 24u, 24u, 5u, 10u, {7u, 8u, 4u}},
    {ChapterId::Shisu, "SCENA11", StoryAct::BoatCrossing, 130u, 131u, 0x1Fu, 12u, 24u, 24u, 5u, 11u, {7u, 8u, 4u}},
    {ChapterId::BlackShip, "SCENA12", StoryAct::BoatCrossing, 188u, 134u, 0x3Fu, 13u, 80u, 30u, 4u, 12u, {7u, 8u, 2u}},
    {ChapterId::Dragnier, "SCENA13", StoryAct::Adult, 126u, 144u, 0x1Eu, 14u, 20u, 20u, 5u, 13u, {7u, 8u, 2u}},
    {ChapterId::DesertOfDeath, "SCENA14", StoryAct::Endgame, 150u, 149u, 0x31u, 15u, 20u, 20u, 5u, 14u, {7u, 8u, 2u}},
    {ChapterId::MyriaStation, "SCENA15", StoryAct::Endgame, 167u, 198u, 0x3Fu, 17u, 16u, 16u, 5u, 15u, {7u, 8u, 2u}},
    {ChapterId::Title, "SCENA16", StoryAct::TitleOrStub, 31u, 31u, 0u, 17u, 0u, 0u, 0u, 0u, {0u, 0xFFu, 0xFFu}},
    {ChapterId::Ending, "SCENA17", StoryAct::Endgame, 199u, 199u, 0u, 18u, 0u, 0u, 0u, 0u, {7u, 8u, 2u}},
    {ChapterId::Unused18, "SCENA18", StoryAct::TitleOrStub, 0u, 0u, 0u, 19u, 0u, 0u, 0u, 0u, {0xFFu, 0xFFu, 0xFFu}},
    {ChapterId::Unused19, "SCENA19", StoryAct::TitleOrStub, 0u, 0u, 0u, 19u, 0u, 0u, 0u, 0u, {0xFFu, 0xFFu, 0xFFu}},
}};

} // namespace

Span<const ChapterSpec> AllChapterSpecs() noexcept {
    return kChapterSpecs;
}

const ChapterSpec* FindChapterSpec(u8 scenario_id) noexcept {
    if (scenario_id >= kChapterCount) return nullptr;
    return &kChapterSpecs[scenario_id];
}

u8 ComputeNextScenarioChapter(u8 current_scenario_id) noexcept {
    u8 next = static_cast<u8>(current_scenario_id + 1u);
    if (next == static_cast<u8>(ChapterId::Title)) {
        next = static_cast<u8>(ChapterId::Ending);
    }
    if (next >= kChapterCount) next = static_cast<u8>(ChapterId::Unused19);
    return next;
}

i32 MatchAreaTriggerTable(Span<const AreaStepTrigger> triggers, u16 current_area_id, u16 cell_x, u16 cell_y,
                          u8 leader_facing) noexcept {
    const u8 qx = static_cast<u8>(cell_x & 0xFFu);
    const u8 qy = static_cast<u8>(cell_y & 0xFFu);
    const u8 live_facing = leader_facing & 0x0Fu;

    for (usize i = 0u; i < triggers.size(); ++i) {
        const AreaStepTrigger& entry = triggers[i];
        if (static_cast<u16>(entry.area_id) != current_area_id) continue;
        for (i32 j = static_cast<i32>(entry.span) - 1; j >= 0; --j) {
            bool hit = false;
            if (entry.vertical) {
                hit = (qx == entry.cell_x && qy == static_cast<u8>(entry.cell_y + j));
            } else {
                hit = (qx == static_cast<u8>(entry.cell_x + j) && qy == entry.cell_y);
            }
            if (!hit) continue;
            const u8 req = entry.required_facing & 0x0Fu;
            if (req == 8u || req == live_facing) return static_cast<i32>(i);
            break;
        }
    }
    return -1;
}

void ScenarioSequencer::StartChapter(u8 scenario_id, sim_world::WorldFlagStore& flags) noexcept {
    if (scenario_id >= kChapterCount) return;
    m_state.scenario_id = scenario_id;
    m_state.mode = 0u;
    m_state.staged_actor_slot = 0u;
    m_state.step = 0;
    m_state.sub_step = 0u;
    m_state.timer = 0u;
    m_state.flags = 0u;
    m_state.last_encounter_steps = 0u;
    flags.active_scenario = scenario_id;
    // Exact Scene_Start parity: zeroes the low 4 bytes (first u32 word) of scene_flag_rows[scenario_id].
    for (usize b = 0u; b < 4u; ++b) {
        flags.scenario_flags[scenario_id][b] = 0u;
    }
}

bool ScenarioSequencer::ApplyPendingChapterAdvance(sim_world::WorldFlagStore& flags, sim_world::PhaseStack* phases) {
    if (!m_state.ChapterAdvancePending()) return false;
    u8 next_id = ComputeNextScenarioChapter(m_state.scenario_id);

    if (m_luau != nullptr) {
        const Str tag = std::format("scena{:02}", m_state.scenario_id);
        const auto [val, cancelled] = m_luau->InvokeGameHook("field.scenario_advance", static_cast<f64>(next_id), tag);
        if (cancelled) {
            m_state.flags &= static_cast<u8>(~kScenarioFlagChapterAdvance);
            return false;
        }
        if (std::isfinite(val)) {
            const i64 rounded = static_cast<i64>(std::llround(val));
            if (rounded >= 0 && rounded < static_cast<i64>(kChapterCount)) {
                next_id = static_cast<u8>(rounded);
            }
        }
    }

    StartChapter(next_id, flags);
    if (phases != nullptr && next_id == static_cast<u8>(ChapterId::Ending)) {
        (void)phases->Execute(sim_world::PhaseTransitionRequest{
            .op = sim_world::PhaseTransitionOp::Replace,
            .target_phase = sim_world::GamePhase::Ending,
            .context_id = next_id,
        });
    }
    return true;
}

TriggerMatchResult ScenarioSequencer::EvaluateTriggers(Span<const AreaStepTrigger> triggers, u16 area_id, u16 cell_x,
                                                       u16 cell_y, u8 leader_facing) {
    TriggerMatchResult res{};
    res.matched_index = MatchAreaTriggerTable(triggers, area_id, cell_x, cell_y, leader_facing);
    if (res.matched_index < 0) return res;

    const AreaStepTrigger& hit = triggers[static_cast<usize>(res.matched_index)];
    res.resolved_step = hit.target_step;

    if (m_luau != nullptr) {
        const Str tag = !hit.hook_tag.empty() ? hit.hook_tag : std::format("area{}_{}_{}", area_id, cell_x, cell_y);
        const auto [val, cancelled] =
            m_luau->InvokeGameHook("field.trigger_override", static_cast<f64>(hit.target_step), tag);
        if (cancelled) {
            res.overridden_by_luau = true;
            res.cancelled_by_luau = true;
            return res;
        }
        if (std::isfinite(val)) {
            const u8 override_step = static_cast<u8>(std::clamp<i64>(static_cast<i64>(std::llround(val)), 0, 255));
            if (override_step != hit.target_step) {
                res.overridden_by_luau = true;
                res.resolved_step = override_step;
            }
        }
    }

    m_state.step = static_cast<i8>(res.resolved_step);
    m_state.sub_step = 0u;
    m_state.flags |= kScenarioFlagScriptActive;
    return res;
}

void ScenarioSequencer::StartCutscene(CutsceneSequence sequence, sim_world::PhaseStack* phases) {
    m_cutscene = std::move(sequence);
    m_cutscene_cursor = 0u;
    m_cutscene_active = !m_cutscene.steps.empty();
    if (m_cutscene_active) {
        m_state.flags |= kScenarioFlagScriptActive;
        if (phases != nullptr && phases->Current() != sim_world::GamePhase::Cutscene) {
            (void)phases->Execute(sim_world::PhaseTransitionRequest{
                .op = sim_world::PhaseTransitionOp::Push,
                .target_phase = sim_world::GamePhase::Cutscene,
                .context_id = static_cast<u32>(m_cutscene.chapter),
            });
        }
    }
}

bool ScenarioSequencer::StepCutscene(sim_world::WorldFlagStore& flags, FieldEventBatch& out_events,
                                     sim_world::PhaseStack* phases) {
    if (!m_cutscene_active || m_cutscene_cursor >= m_cutscene.steps.size()) {
        m_cutscene_active = false;
        return false;
    }

    const CutsceneStep& step = m_cutscene.steps[m_cutscene_cursor++];
    switch (step.kind) {
    case CutsceneOpKind::ShowDialogue:
        out_events.dialogues.push_back(DialogueTrigger{
            .message_id = step.id_a,
            .actor_slot = step.id_b,
            .facing = step.arg_u8,
            .dialogue_key = step.text_key,
        });
        break;
    case CutsceneOpKind::EmitAudio:
        out_events.audio_cues.push_back(AudioCue{
            .kind = static_cast<AudioCueKind>(step.arg_u8),
            .cue_id = step.id_a,
        });
        break;
    case CutsceneOpKind::EmitCamera:
        out_events.camera_cues.push_back(CameraCue{
            .kind = static_cast<CameraCueKind>(step.arg_u8),
            .target_angle = step.camera_angle,
            .target_offset_z = static_cast<i16>(step.id_a),
            .frames = static_cast<u8>(step.id_b & 0xFFu),
            .amplitude = static_cast<i16>(step.x_fixed),
        });
        break;
    case CutsceneOpKind::SetScenarioFlag:
        flags.SetScenarioFlag(static_cast<u8>(step.id_a & 0xFFu), step.id_b);
        break;
    case CutsceneOpKind::SetEventFlag:
        flags.SetEventFlag(step.id_a);
        break;
    case CutsceneOpKind::TriggerBattle:
        out_events.battles.push_back(BattleTrigger{
            .encounter_id = step.id_a,
            .formation_id = step.id_b,
            .is_boss = step.flag_bool,
            .is_scripted = true,
            .can_escape = !step.flag_bool,
            .bgm_id = step.arg_u8,
        });
        break;
    case CutsceneOpKind::RequestAreaChange:
        out_events.transitions.push_back(TransitionRequest{
            .target_area_id = step.id_a,
            .dest_x_fixed = step.x_fixed,
            .dest_y_fixed = step.y_fixed,
            .dest_facing = step.arg_u8,
            .is_world_map = sim_world::FindWorldMapRegion(step.id_a) < sim_world::kWorldMapRegionCount,
            .advance_chapter = step.flag_bool,
        });
        if (step.flag_bool) RequestChapterAdvance();
        break;
    case CutsceneOpKind::RequestChapterAdvance:
        RequestChapterAdvance();
        break;
    }

    if (m_cutscene_cursor >= m_cutscene.steps.size()) {
        m_cutscene_active = false;
        m_state.flags &= static_cast<u8>(~kScenarioFlagScriptActive);
        if (phases != nullptr && phases->Current() == sim_world::GamePhase::Cutscene) {
            (void)phases->Execute(sim_world::PhaseTransitionRequest{.op = sim_world::PhaseTransitionOp::Pop});
        }
    }
    return true;
}

} // namespace bof3::sim_field
