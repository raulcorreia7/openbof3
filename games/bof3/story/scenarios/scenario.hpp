#pragma once

// [bof3:story.scenarios] Unified data-driven scenario contract (SCENA00..SCENA19),
// declarative ScenarioBeatSpec tables, ending credits, and New Game+ carryover.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/story_registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <span>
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

// Story chapter IDs (SCENA00..SCENA19).
inline constexpr u32 kScenarioIdDaunaMine = 0u;
inline constexpr u32 kScenarioIdCedarWoods = 1u;
inline constexpr u32 kScenarioIdMcNeilManor = 2u;
inline constexpr u32 kScenarioIdWyndia = 3u;
inline constexpr u32 kScenarioIdMomoTower = 4u;
inline constexpr u32 kScenarioIdContest = 5u;
inline constexpr u32 kScenarioIdRhapala = 6u;
inline constexpr u32 kScenarioIdAngelTower = 7u;
inline constexpr u32 kScenarioIdAdultMine = 8u;
inline constexpr u32 kScenarioIdAdultTimeskip = 8u;
inline constexpr u32 kScenarioIdHiddenFactory = 9u;
inline constexpr u32 kScenarioIdSeaAndGuild = 10u;
inline constexpr u32 kScenarioIdShisuVoyage = 11u;
inline constexpr u32 kScenarioIdBlackShip = 12u;
inline constexpr u32 kScenarioIdDragnier = 13u;
inline constexpr u32 kScenarioIdDesertCaerXhan = 14u;
inline constexpr u32 kScenarioIdMyriaStation = 15u;
inline constexpr u32 kScenarioIdAdultTransition = 16u;
inline constexpr u32 kScenarioIdEndingCredits = 17u;
inline constexpr u32 kScenarioIdPostGameRematch = 18u;
inline constexpr u32 kScenarioIdNewGamePlus = 19u;

inline constexpr u32 kChildhoodScenarioMinId = kScenarioIdMcNeilManor;
inline constexpr u32 kChildhoodScenarioMaxId = kScenarioIdAngelTower;
inline constexpr usize kChildhoodScenarioCount = 6u;
inline constexpr u32 kAdultScenarioMinId = kScenarioIdAdultTimeskip;
inline constexpr u32 kAdultScenarioMaxId = kScenarioIdNewGamePlus;
inline constexpr usize kAdultScenarioCount = 12u;
inline constexpr usize kScenarioScriptVarCount = 4u;

// Childhood story flags (SCENA02..SCENA07).
inline constexpr u32 kFlagScena02ManorApproach = 0x0201u;
inline constexpr u32 kFlagScena02AmalgamDefeated = 0x0202u;
inline constexpr u32 kFlagScena02BalioSunderAmbush = 0x0203u;
inline constexpr u32 kFlagScena02ReiTeepoSplit = 0x0204u;
inline constexpr u32 kFlagScena02BunyanRecovered = 0x0205u;
inline constexpr u32 kFlagScena03CastleEscaped = 0x0301u;
inline constexpr u32 kFlagScena03HideSeekCleared = 0x0302u;
inline constexpr u32 kFlagScena03CatacombsCleared = 0x0303u;
inline constexpr u32 kFlagScena03BoumoreCrossed = 0x0304u;
inline constexpr u32 kFlagScena04TowerEntered = 0x0401u;
inline constexpr u32 kFlagScena04RocketLaunched = 0x0402u;
inline constexpr u32 kFlagScena04MutantDefeated = 0x0403u;
inline constexpr u32 kFlagScena04PecoBorn = 0x0404u;
inline constexpr u32 kFlagScena05PrelimsCleared = 0x0501u;
inline constexpr u32 kFlagScena05EmitaiDefeated = 0x0502u;
inline constexpr u32 kFlagScena05GarrJoined = 0x0503u;
inline constexpr u32 kFlagScena05StallionDefeated = 0x0504u;
inline constexpr u32 kFlagScena06BeydCleared = 0x0601u;
inline constexpr u32 kFlagScena06BeaconLit = 0x0602u;
inline constexpr u32 kFlagScena06GazerDefeated = 0x0603u;
inline constexpr u32 kFlagScena06ZubloCleared = 0x0604u;
inline constexpr u32 kFlagScena07UrkanCleared = 0x0701u;
inline constexpr u32 kFlagScena07DolphinDefeated = 0x0702u;
inline constexpr u32 kFlagScena07TowerDoorOpened = 0x0703u;
inline constexpr u32 kFlagScena07ChildhoodComplete = 0x0704u;

// Adult story, ending, and clear-save flags & constants (SCENA08..SCENA19).
inline constexpr u8 kMyriaChoiceUndecided = 0u;
inline constexpr u8 kMyriaChoiceAccept = 1u;
inline constexpr u8 kMyriaChoiceRefuse = 2u;
inline constexpr u32 kCreditsVisibleRows = 16u;
inline constexpr u32 kCreditsLineHeightPx = 22u;
inline constexpr u32 kFlagClearSaveComplete = 146u;
inline constexpr u32 kClearSaveResetFlagFirst = 9u;
inline constexpr u32 kClearSaveResetFlagEnd = 23u;
inline constexpr u32 kEndingBgmId = 0x96u;
inline constexpr u32 kClearSaveBgmId = 0x6Fu;
inline constexpr u32 kClearSaveSpawnArea = 143u;
inline constexpr u32 kClearSaveSpawnX = 15u;
inline constexpr u32 kClearSaveSpawnY = 33u;

inline constexpr u32 kFlagAdultZombieDragonCleared = 0x0801u;
inline constexpr u32 kFlagAdultReiReunited = 0x0802u;
inline constexpr u32 kFlagAdultGarrTempleCleared = 0x0803u;
inline constexpr u32 kFlagHiddenFactoryCleared = 0x0901u;
inline constexpr u32 kFlagYggdrasilCommuneDone = 0x0902u;
inline constexpr u32 kFlagGaistDefeated = 0x0A01u;
inline constexpr u32 kFlagShipPartsComplete = 0x0A02u;
inline constexpr u32 kFlagShisuDishServed = 0x0B01u;
inline constexpr u32 kFlagZigBoatCrossed = 0x0B02u;
inline constexpr u32 kFlagBlackShipBoostCleared = 0x0C01u;
inline constexpr u32 kFlagAmmoniteDefeated = 0x0C02u;
inline constexpr u32 kFlagContainerYardCleared = 0x0D01u;
inline constexpr u32 kFlagDragnierElderDefeated = 0x0D02u;
inline constexpr u32 kFlagDesertCrossed = 0x0E01u;
inline constexpr u32 kFlagCaerXhanLiftCleared = 0x0E02u;
inline constexpr u32 kFlagMyriaChimeraDefeated = 0x0F01u;
inline constexpr u32 kFlagMyriaTeepoDefeated = 0x0F02u;
inline constexpr u32 kFlagEndingBadAccepted = 0x0F03u;
inline constexpr u32 kFlagMyriaFinalDefeated = 0x0F04u;
inline constexpr u32 kFlagMyriaEscapeComplete = 0x0F05u;
inline constexpr u32 kFlagEndingGoodComplete = 0x1101u;
inline constexpr u32 kFlagCreditsRollComplete = 0x1102u;
inline constexpr u32 kFlagNewGamePlusArmed = 0x1301u;

// Sentinel values for declarative ScenarioBeatSpec tables.
inline constexpr u32 kBeatNoBattle = 0u;
inline constexpr u32 kBeatNoWarp = 0xFFFFFFFFu;
inline constexpr u32 kBeatNoPalette = 0u;
inline constexpr u32 kBeatNoPartyPreset = 0u;
inline constexpr u32 kBeatNoAdvance = 0u;
inline constexpr u32 kBeatNoMessage = 0u;
inline constexpr u32 kBeatNoSe = 0u;
inline constexpr u32 kBeatNoXa = 0u;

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
};

struct ScenarioHost {
    ScenarioState state{};
    PsxPrimEmitter* prim_emitter = nullptr;
    std::vector<ScenarioAction> actions{};
    std::vector<std::pair<u32, bool>> flags{};

    void Emit(ScenarioAction action) { actions.push_back(action); }

    void SetFlag(u32 flag_id, bool value = true) {
        bool updated = false;
        for (auto& [k, v] : flags) {
            if (k == flag_id) {
                v = value;
                updated = true;
                break;
            }
        }
        if (!updated) flags.emplace_back(flag_id, value);
        Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetFlag, .param_a = flag_id, .param_b = value ? 1u : 0u});
    }

    [[nodiscard]] bool TestFlag(u32 flag_id) const noexcept {
        for (const auto& [k, v] : flags) {
            if (k == flag_id) return v;
        }
        return false;
    }
};

// Declarative story beat specification (used uniformly across Act 1, Childhood, and Adult chapters).
struct ScenarioBeatSpec {
    u8 step = 0u;
    u32 trigger_area = 0u;
    u32 alt_trigger_area = 0u;
    u16 trigger_x = 0u;
    u16 trigger_y = 0u;
    u32 completion_flag = 0u;
    u32 secondary_flag = 0u;
    u32 message_id = kBeatNoMessage;
    u32 battle_id = kBeatNoBattle;
    u32 warp_area = kBeatNoWarp;
    u32 warp_x = 0u;
    u32 warp_y = 0u;
    u32 party_preset = kBeatNoPartyPreset;
    u32 palette_id = kBeatNoPalette;
    u32 se_id = kBeatNoSe;
    u32 xa_id = kBeatNoXa;
    u32 advance_scenario = kBeatNoAdvance;
    bool shake_camera = false;
    bool fade_out = false;
};

struct ScenarioTableSpec {
    u32 scenario_id = 0u;
    u32 bgm_id = 0u;
    u32 initial_party_preset = kBeatNoPartyPreset;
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
    StrView name{};
    void (*on_init)(ScenarioHost& host) = nullptr;
    void (*on_frame)(ScenarioHost& host) = nullptr;
    i32 (*probe_position)(ScenarioHost& host, u16 x, u16 y) = nullptr;
    void (*dispatch_state)(ScenarioHost& host, u8 step) = nullptr;
};

enum class MyriaEndingChoice : u8 {
    Undecided = kMyriaChoiceUndecided,
    Accept = kMyriaChoiceAccept,
    Refuse = kMyriaChoiceRefuse,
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
    u32 start_scenario_id = kScenarioIdDaunaMine;
    u32 start_area_id = 23u;
    u32 clear_count = 0u;
    u32 zenny = 0u;
    u32 unlocked_gene_mask = 0u;
    u32 unlocked_master_mask = 0u;
    bool clear_flag_set = false;
    std::vector<u32> cleared_flags{};
};

// Shared declarative scenario runner & effect helpers.
void InitScenarioBase(ScenarioHost& host, u32 scenario_id, u32 bgm_id, u32 party_preset = kBeatNoPartyPreset);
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

[[nodiscard]] ScenarioProgram MakeScena00Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena01Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena02Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena03Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena04Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena05Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena06Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena07Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena08Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena09Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena10Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena11Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena12Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena13Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena14Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena15Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena16Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena17Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena18Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena19Program() noexcept;

} // namespace bof3::story
