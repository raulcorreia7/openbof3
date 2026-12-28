#pragma once

// [bof3:story.scenarios] Data-driven story chapter contract (SCENA00..SCENA19),
// fluent ScenarioHost / ScenarioAction builders, declarative beats, ending credits, and NG+ carryover.
// Source: bof3-decomp src/overlays/scenario/scena00/00/ .. scena19/00/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace bof3::story {

using ::core::f32;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kChildhoodScenarioCount = 6u;
inline constexpr usize kAdultScenarioCount = 12u;
inline constexpr usize kScenarioScriptVarCount = 4u;

struct CreditsLayoutConfig {
    u32 visible_rows = 16u;
    u32 line_height_px = 22u;
};
inline constexpr CreditsLayoutConfig kCreditsLayout{};

struct ClearSaveConfig {
    u32 reset_flag_first = 9u;
    u32 reset_flag_end = 23u;
    Location spawn = kLocations.dragnier_surface;
};
inline constexpr ClearSaveConfig kClearSave{};

struct ScenarioState {
    u8 scenario_id = 0u;
    u8 step = 0u;
    u8 sub_step = 0u;
    u16 timer = 0u;
    u32 area_id = 0u;
    u32 party_size = 1u;
    u32 pressed_mask = 0u;
    u32 frame_count = 0u;
    bool script_active = false;
    bool fade_busy = false;
    bool message_busy = false;
    bool battle_busy = false;
    bool xa_idle = true;
    std::array<u8, kScenarioScriptVarCount> script_vars{};
};

struct ScenarioAction {
    enum class Kind : u8 {
        None = 0,
        WarpArea,
        StartBattle,
        RequestMessage,
        FadeOut,
        FadeIn,
        PlayBgm,
        PlaySe,
        StartXa,
        SetFlag,
        SetupParty,
        SetCellPalette,
        ShakeCamera,
        AdvanceScenario,
    };

    Kind kind = Kind::None;
    u32 area_id = 0u;
    u32 param_a = 0u;
    u32 param_b = 0u;
    u32 param_c = 0u;

    [[nodiscard]] static constexpr ScenarioAction Warp(u32 area, Cell pos) noexcept {
        return {.kind = Kind::WarpArea, .area_id = area, .param_a = pos.x, .param_b = pos.y};
    }
    [[nodiscard]] static constexpr ScenarioAction Warp(Area area, Cell pos) noexcept { return Warp(Id(area), pos); }
    [[nodiscard]] static constexpr ScenarioAction Warp(Location loc) noexcept { return Warp(loc.area, loc.cell); }

    [[nodiscard]] static constexpr ScenarioAction Battle(u32 area, u32 encounter) noexcept {
        return {.kind = Kind::StartBattle, .area_id = area, .param_a = encounter};
    }
    [[nodiscard]] static constexpr ScenarioAction Battle(Area area, Encounter encounter) noexcept {
        return Battle(Id(area), Id(encounter));
    }

    [[nodiscard]] static constexpr ScenarioAction Message(u32 area, u32 message_id) noexcept {
        return {.kind = Kind::RequestMessage, .area_id = area, .param_a = message_id};
    }
    [[nodiscard]] static constexpr ScenarioAction Message(Area area, u32 message_id) noexcept {
        return Message(Id(area), message_id);
    }

    [[nodiscard]] static constexpr ScenarioAction FadeOut() noexcept { return {.kind = Kind::FadeOut}; }
    [[nodiscard]] static constexpr ScenarioAction FadeIn() noexcept { return {.kind = Kind::FadeIn}; }

    [[nodiscard]] static constexpr ScenarioAction PlayBgm(u32 bgm) noexcept {
        return {.kind = Kind::PlayBgm, .param_a = bgm};
    }
    [[nodiscard]] static constexpr ScenarioAction PlayBgm(Bgm bgm) noexcept { return PlayBgm(Id(bgm)); }

    [[nodiscard]] static constexpr ScenarioAction PlaySfx(u32 sfx) noexcept {
        return {.kind = Kind::PlaySe, .param_a = sfx};
    }
    [[nodiscard]] static constexpr ScenarioAction PlaySfx(Sfx sfx) noexcept { return PlaySfx(Id(sfx)); }

    [[nodiscard]] static constexpr ScenarioAction PlayVoice(u32 xa_id) noexcept {
        return {.kind = Kind::StartXa, .param_a = xa_id};
    }

    [[nodiscard]] static constexpr ScenarioAction Flag(u32 flag_id, bool value = true) noexcept {
        return {.kind = Kind::SetFlag, .param_a = flag_id, .param_b = value ? 1u : 0u};
    }
    [[nodiscard]] static constexpr ScenarioAction Flag(StoryFlag flag, bool value = true) noexcept {
        return Flag(Id(flag), value);
    }

    [[nodiscard]] static constexpr ScenarioAction Party(u32 preset) noexcept {
        return {.kind = Kind::SetupParty, .param_a = preset};
    }
    [[nodiscard]] static constexpr ScenarioAction Party(PartyPreset preset) noexcept { return Party(Id(preset)); }

    [[nodiscard]] static constexpr ScenarioAction CellPalette(u32 area, Cell cell, u16 palette_id) noexcept {
        return {
            .kind = Kind::SetCellPalette, .area_id = area, .param_a = cell.x, .param_b = cell.y, .param_c = palette_id};
    }
    [[nodiscard]] static constexpr ScenarioAction CellPalette(Area area, Cell cell, u16 palette_id) noexcept {
        return CellPalette(area == Area::None ? 0u : Id(area), cell, palette_id);
    }

    [[nodiscard]] static constexpr ScenarioAction ShakeCamera(u32 intensity = 1u) noexcept {
        return {.kind = Kind::ShakeCamera, .param_a = intensity};
    }

    [[nodiscard]] static constexpr ScenarioAction Advance(u32 next_chapter) noexcept {
        return {.kind = Kind::AdvanceScenario, .param_a = next_chapter};
    }
    [[nodiscard]] static constexpr ScenarioAction Advance(Chapter next) noexcept { return Advance(Id(next)); }
};

// Declarative trigger entry for ProbeTriggers().
struct ScenarioTrigger {
    Area area = Area::None;
    Area alt_area = Area::None;
    Cell cell{};
    StoryFlag unless_flag = StoryFlag::None;
    u8 step = 0u;
    i32 result = 0;
};

struct ScenarioProgram;

struct ScenarioHost {
    ScenarioState state{};
    PsxPrimEmitter* prim_emitter = nullptr;
    const ScenarioProgram* program = nullptr;
    std::vector<ScenarioAction> actions{};
    std::vector<std::pair<u32, bool>> flags{};

    ScenarioHost& Emit(ScenarioAction action) {
        actions.push_back(action);
        return *this;
    }

    ScenarioHost& SetFlag(u32 flag_id, bool value = true) {
        bool updated = false;
        for (auto& [k, v] : flags) {
            if (k == flag_id) {
                v = value;
                updated = true;
                break;
            }
        }
        if (!updated) flags.emplace_back(flag_id, value);
        return Emit(ScenarioAction::Flag(flag_id, value));
    }
    ScenarioHost& Flag(StoryFlag flag, bool value = true) { return SetFlag(Id(flag), value); }

    [[nodiscard]] bool TestFlag(u32 flag_id) const noexcept {
        for (const auto& [k, v] : flags) {
            if (k == flag_id) return v;
        }
        return false;
    }
    [[nodiscard]] bool HasFlag(StoryFlag flag) const noexcept { return TestFlag(Id(flag)); }

    ScenarioHost& WarpTo(Area area, Cell pos) { return Emit(ScenarioAction::Warp(area, pos)); }
    ScenarioHost& WarpTo(Location loc) { return Emit(ScenarioAction::Warp(loc)); }
    ScenarioHost& WarpTo(u32 area_id, Cell pos) { return Emit(ScenarioAction::Warp(area_id, pos)); }

    ScenarioHost& StartBattle(Area area, Encounter encounter) { return Emit(ScenarioAction::Battle(area, encounter)); }
    ScenarioHost& StartBattle(u32 area_id, u32 encounter_id) {
        return Emit(ScenarioAction::Battle(area_id, encounter_id));
    }

    ScenarioHost& ShowMessage(Area area, u32 msg_id) { return Emit(ScenarioAction::Message(area, msg_id)); }
    ScenarioHost& ShowMessage(u32 area_id, u32 msg_id) { return Emit(ScenarioAction::Message(area_id, msg_id)); }

    ScenarioHost& FadeOut() { return Emit(ScenarioAction::FadeOut()); }
    ScenarioHost& FadeIn() { return Emit(ScenarioAction::FadeIn()); }

    ScenarioHost& PlayBgm(Bgm bgm) { return Emit(ScenarioAction::PlayBgm(bgm)); }
    ScenarioHost& PlayBgm(u32 bgm_id) { return Emit(ScenarioAction::PlayBgm(bgm_id)); }

    ScenarioHost& PlaySfx(Sfx sfx) { return Emit(ScenarioAction::PlaySfx(sfx)); }
    ScenarioHost& PlaySfx(u32 sfx_id) { return Emit(ScenarioAction::PlaySfx(sfx_id)); }

    ScenarioHost& PlayVoice(u32 xa_id) { return Emit(ScenarioAction::PlayVoice(xa_id)); }
    ScenarioHost& SetParty(PartyPreset preset) { return Emit(ScenarioAction::Party(preset)); }
    ScenarioHost& SetParty(u32 preset_id) { return Emit(ScenarioAction::Party(preset_id)); }
    ScenarioHost& ShakeCamera(u32 intensity = 1u) { return Emit(ScenarioAction::ShakeCamera(intensity)); }
    ScenarioHost& AdvanceTo(Chapter next) { return Emit(ScenarioAction::Advance(next)); }
    ScenarioHost& AdvanceTo(u32 next_id) { return Emit(ScenarioAction::Advance(next_id)); }

    ScenarioHost& PaintCell(Area area, Cell cell, u16 palette_id) {
        if (prim_emitter != nullptr) {
            prim_emitter->CellSetPalette(cell.x, cell.y, palette_id);
        }
        return Emit(ScenarioAction::CellPalette(area, cell, palette_id));
    }

    ScenarioHost& EnterStep(u8 step) noexcept {
        state.step = step;
        state.sub_step = 0u;
        state.script_active = true;
        return *this;
    }

    template <typename StepEnum>
        requires std::is_enum_v<StepEnum>
    ScenarioHost& EnterStep(StepEnum step) noexcept {
        return EnterStep(static_cast<u8>(std::to_underlying(step)));
    }

    ScenarioHost& FinishStep() noexcept {
        state.script_active = false;
        state.step = 0u;
        state.sub_step = 0u;
        return *this;
    }

    bool RunBattleStep(Area area, Encounter encounter, StoryFlag on_clear = StoryFlag::None) {
        if (state.sub_step == 0u) {
            StartBattle(area, encounter);
            state.sub_step = 1u;
            return false;
        }
        if (state.battle_busy) return false;
        if (on_clear != StoryFlag::None) Flag(on_clear);
        FinishStep();
        return true;
    }

    bool RunMessageStep(Area area, u32 message_id, StoryFlag on_clear = StoryFlag::None) {
        if (state.sub_step == 0u) {
            ShowMessage(area, message_id);
            state.sub_step = 1u;
            return false;
        }
        if (state.message_busy) return false;
        if (on_clear != StoryFlag::None) Flag(on_clear);
        FinishStep();
        return true;
    }

    [[nodiscard]] i32 ProbeTriggers(Cell pos, std::span<const ScenarioTrigger> triggers) noexcept {
        for (const auto& trig : triggers) {
            const bool area_match =
                state.area_id == Id(trig.area) || (trig.alt_area != Area::None && state.area_id == Id(trig.alt_area));
            if (!area_match || pos != trig.cell) continue;
            if (trig.unless_flag != StoryFlag::None && HasFlag(trig.unless_flag)) continue;
            EnterStep(trig.step);
            return trig.result;
        }
        return -1;
    }
};

// Declarative story beat specification (used uniformly across Act 1, Childhood, and Adult chapters).
struct ScenarioBeatSpec {
    u8 step = 0u;
    Area trigger_area = Area::None;
    Area alt_trigger_area = Area::None;
    Cell trigger{};
    StoryFlag completion_flag = StoryFlag::None;
    StoryFlag secondary_flag = StoryFlag::None;
    u32 message_id = 0u;
    Encounter battle = Encounter::None;
    Area warp_area = Area::None;
    Cell warp{};
    PartyPreset party_preset = PartyPreset::None;
    u16 palette_id = 0u;
    Sfx sfx = Sfx::None;
    u32 xa_id = 0u;
    Chapter advance_to = Chapter::None;
    bool shake_camera = false;
    bool fade_out = false;
    ::core::StrID script_hook_id{};
};

struct ScenarioTableSpec {
    Chapter chapter = Chapter::DaunaMine;
    Bgm bgm = Bgm::None;
    PartyPreset initial_party = PartyPreset::None;
    std::span<const ScenarioBeatSpec> beats{};
};

struct ScenarioEffectQuad {
    f32 x0 = 0.0f;
    f32 y0 = 0.0f;
    f32 w = 0.0f;
    f32 h = 0.0f;
    u8 r = 0u;
    u8 g = 0u;
    u8 b = 0u;
    PsxAbrMode abr = PsxAbrMode::HalfAlpha;
};

struct ScenarioProgram {
    u32 scenario_id = 0u;
    Str name{};
    Bgm initial_bgm = Bgm::None;
    PartyPreset initial_party = PartyPreset::None;
    std::vector<ScenarioBeatSpec> beats{};
    ::core::StrID script_hook_id{};
    void* userdata = nullptr;
    void (*on_init)(ScenarioHost& host) = nullptr;
    void (*on_frame)(ScenarioHost& host) = nullptr;
    i32 (*probe_position)(ScenarioHost& host, u16 x, u16 y) = nullptr;
    void (*dispatch_state)(ScenarioHost& host, u8 step) = nullptr;

    void Init(ScenarioHost& host) const;
    void Tick(ScenarioHost& host) const;
    [[nodiscard]] i32 Probe(ScenarioHost& host, u16 x, u16 y) const;
    void Dispatch(ScenarioHost& host, u8 step) const;
};

enum class MyriaEndingChoice : u8 {
    Undecided = 0u,
    Accept = 1u,
    Refuse = 2u,
};

struct EndingCreditsState {
    u32 line_index = 0u;
    u32 scroll_px = 0u;
    u32 total_lines = 0u;
    u32 frames_elapsed = 0u;
    bool finished = false;
};

struct NewGamePlusCarryover {
    u32 clear_count = 0u;
    u32 zenny = 0u;
    u32 unlocked_gene_mask = 0u;
    u32 unlocked_master_mask = 0u;
    bool carry_zenny = true;
    bool carry_genes = true;
    bool carry_masters = true;
};

struct NewGamePlusResult {
    u32 start_scenario_id = Id(Chapter::DaunaMine);
    u32 start_area_id = Id(Area::DaunaMineEntrance);
    u32 clear_count = 0u;
    u32 zenny = 0u;
    u32 unlocked_gene_mask = 0u;
    u32 unlocked_master_mask = 0u;
    bool clear_flag_set = false;
    std::vector<u32> cleared_flags{};
};

// Shared declarative scenario runner & effect helpers.
void InitChapter(ScenarioHost& host, Chapter chapter, Bgm bgm, PartyPreset party = PartyPreset::None);
void InitScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table);
void DispatchScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u8 step);
[[nodiscard]] i32 ProbeScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u16 x, u16 y);
void FrameScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table);
void EmitScenarioEffectQuad(PsxPrimEmitter* emitter, const ScenarioEffectQuad& spec);
void EmitScenarioSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius);

// Ending credits & New Game+ carryover.
[[nodiscard]] bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter = nullptr);
[[nodiscard]] NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover);

// Registration APIs (per-act and unified).
void RegisterAct1ScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry);
void RegisterChildhoodScenarios(ProgramRegistry<ScenarioProgram>& registry);
void RegisterAdultScenarios(ProgramRegistry<ScenarioProgram>& registry);
void RegisterAllScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry);

// Organic chapter constructors.
[[nodiscard]] ScenarioProgram MakeDaunaMineChapter();
[[nodiscard]] ScenarioProgram MakeCedarWoodsChapter();
[[nodiscard]] ScenarioProgram MakeMcNeilManorChapter();
[[nodiscard]] ScenarioProgram MakeWyndiaChapter();
[[nodiscard]] ScenarioProgram MakeMomoTowerChapter();
[[nodiscard]] ScenarioProgram MakeContestChapter();
[[nodiscard]] ScenarioProgram MakeRhapalaChapter();
[[nodiscard]] ScenarioProgram MakeAngelTowerChapter();
[[nodiscard]] ScenarioProgram MakeAdultTimeskipChapter();
[[nodiscard]] ScenarioProgram MakeHiddenFactoryChapter();
[[nodiscard]] ScenarioProgram MakeSeaAndGuildChapter();
[[nodiscard]] ScenarioProgram MakeShisuVoyageChapter();
[[nodiscard]] ScenarioProgram MakeBlackShipChapter();
[[nodiscard]] ScenarioProgram MakeDragnierChapter();
[[nodiscard]] ScenarioProgram MakeDesertCaerXhanChapter();
[[nodiscard]] ScenarioProgram MakeMyriaStationChapter();
[[nodiscard]] ScenarioProgram MakeAdultTransitionChapter();
[[nodiscard]] ScenarioProgram MakeEndingCreditsChapter();
[[nodiscard]] ScenarioProgram MakePostGameRematchChapter();
[[nodiscard]] ScenarioProgram MakeNewGamePlusChapter();

} // namespace bof3::story
