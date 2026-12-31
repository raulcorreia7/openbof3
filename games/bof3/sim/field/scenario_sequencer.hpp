#pragma once

// Pure headless C++23 Data-Driven & Luau-Scriptable Scenario & Cutscene
// Sequencer covering all 20 BOF3 chapters (SCENA00..SCENA19) from Act 1
// Childhood through Act 2 Adult -> Boat -> Myria Station -> Ending.
// Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <bof3/sim/field/actor_vm.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <vector>

namespace bof3::sim_field {

inline constexpr usize kChapterCount = 20u;
inline constexpr u8 kScenarioFlagCameraMoving = 1u << 5u;
inline constexpr u8 kScenarioFlagScriptActive = 1u << 6u;
inline constexpr u8 kScenarioFlagChapterAdvance = 1u << 7u;

enum class StoryAct : u8 {
    Childhood = 0u,
    Adult,
    BoatCrossing,
    Endgame,
    TitleOrStub,
};

enum class ChapterId : u8 {
    NewGame = 0u,
    CedarWoods = 1u,
    McNeilManor = 2u,
    Wyndia = 3u,
    MomoTower = 4u,
    Contest = 5u,
    Rhapala = 6u,
    AngelTower = 7u,
    AdultDauna = 8u,
    HiddenFactory = 9u,
    JunkTown = 10u,
    Shisu = 11u,
    BlackShip = 12u,
    Dragnier = 13u,
    DesertOfDeath = 14u,
    MyriaStation = 15u,
    Title = 16u,
    Ending = 17u,
    Unused18 = 18u,
    Unused19 = 19u,
};

struct ChapterSpec {
    ChapterId id = ChapterId::NewGame;
    StrView code_name{};
    StoryAct act = StoryAct::Childhood;
    u16 entry_area_id = 0u;
    u16 completion_area_id = 0u;
    u8 completion_flag_bit = 0u;
    u8 next_chapter_id = 0u;
    u16 transition_dest_x_cell = 0u;
    u16 transition_dest_y_cell = 0u;
    u8 transition_dest_facing = 0u;
    u32 key_boss_id = 0u;
    std::array<u8, 3u> canonical_party{};
};

// Exact 5-byte retail trigger table entry matching Game_FindAreaTrigger.
struct AreaStepTrigger {
    u8 area_id = 0u;
    u8 cell_x = 0u;
    u8 cell_y = 0u;
    u8 required_facing = 8u; // 8 = any facing, 0..7 = exact leader facing
    bool vertical = false;
    u8 span = 1u;
    u8 target_step = 0u;
    Str hook_tag{};
};

enum class CutsceneOpKind : u8 {
    ShowDialogue = 0u,
    EmitAudio,
    EmitCamera,
    SetScenarioFlag,
    SetEventFlag,
    TriggerBattle,
    RequestAreaChange,
    RequestChapterAdvance,
};

struct CutsceneStep {
    CutsceneOpKind kind = CutsceneOpKind::ShowDialogue;
    u16 id_a = 0u;
    u16 id_b = 0u;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
    u8 arg_u8 = 0u;
    bool flag_bool = false;
    CameraAngle3 camera_angle{};
    Str text_key{};
};

struct CutsceneSequence {
    Str id{};
    ChapterId chapter = ChapterId::NewGame;
    std::vector<CutsceneStep> steps{};
};

struct ScenarioProgressState {
    u8 scenario_id = 0u;
    u8 flags = 0u;
    u8 mode = 0u;
    u8 staged_actor_slot = 0u;
    i8 step = 0;
    u8 sub_step = 0u;
    u16 timer = 0u;
    u16 last_encounter_steps = 0u;

    [[nodiscard]] bool ChapterAdvancePending() const noexcept { return (flags & kScenarioFlagChapterAdvance) != 0u; }
    [[nodiscard]] bool ScriptActive() const noexcept { return (flags & kScenarioFlagScriptActive) != 0u; }
    [[nodiscard]] bool operator==(const ScenarioProgressState&) const noexcept = default;
};

struct TriggerMatchResult {
    i32 matched_index = -1;
    bool overridden_by_luau = false;
    bool cancelled_by_luau = false;
    u8 resolved_step = 0u;
};

// Complete canonical metadata table for SCENA00..SCENA19.
[[nodiscard]] Span<const ChapterSpec> AllChapterSpecs() noexcept;
[[nodiscard]] const ChapterSpec* FindChapterSpec(u8 scenario_id) noexcept;

// Exact Game_EnterArea retail chapter progression rule (skips SCENARIO_TITLE = 16 -> 17).
[[nodiscard]] u8 ComputeNextScenarioChapter(u8 current_scenario_id) noexcept;

// Exact Game_FindAreaTrigger parity (5-byte trigger span + facing check).
[[nodiscard]] i32 MatchAreaTriggerTable(Span<const AreaStepTrigger> triggers, u16 current_area_id, u16 cell_x,
                                        u16 cell_y, u8 leader_facing) noexcept;

class ScenarioSequencer {
public:
    ScenarioSequencer() = default;

    void AttachLuauHost(sim::LuauHost* luau) noexcept { m_luau = luau; }
    [[nodiscard]] sim::LuauHost* LuauHost() const noexcept { return m_luau; }

    [[nodiscard]] ScenarioProgressState& State() noexcept { return m_state; }
    [[nodiscard]] const ScenarioProgressState& State() const noexcept { return m_state; }

    // Exact Scene_Start parity: resets scenario fields and clears first 4 bytes of scene_flag_rows[scenario_id].
    void StartChapter(u8 scenario_id, sim_world::WorldFlagStore& flags) noexcept;

    // Exact Scene_RequestChapterAdvance parity.
    void RequestChapterAdvance() noexcept { m_state.flags |= kScenarioFlagChapterAdvance; }

    // Executes pending chapter advance on area entry (matches Game_EnterArea + optional Luau hook override).
    [[nodiscard]] bool ApplyPendingChapterAdvance(sim_world::WorldFlagStore& flags,
                                                  sim_world::PhaseStack* phases = nullptr);

    // Evaluates area step triggers with optional Luau "field.trigger_override" hook.
    [[nodiscard]] TriggerMatchResult EvaluateTriggers(Span<const AreaStepTrigger> triggers, u16 area_id, u16 cell_x,
                                                      u16 cell_y, u8 leader_facing);

    // Data-driven cutscene sequencing emitting declarative FieldEventBatch outputs.
    void StartCutscene(CutsceneSequence sequence, sim_world::PhaseStack* phases = nullptr);
    [[nodiscard]] bool CutsceneActive() const noexcept { return m_cutscene_active; }
    [[nodiscard]] usize CutsceneCursor() const noexcept { return m_cutscene_cursor; }
    [[nodiscard]] bool StepCutscene(sim_world::WorldFlagStore& flags, FieldEventBatch& out_events,
                                    sim_world::PhaseStack* phases = nullptr);

private:
    ScenarioProgressState m_state{};
    sim::LuauHost* m_luau = nullptr;
    CutsceneSequence m_cutscene{};
    usize m_cutscene_cursor = 0u;
    bool m_cutscene_active = false;
};

} // namespace bof3::sim_field
