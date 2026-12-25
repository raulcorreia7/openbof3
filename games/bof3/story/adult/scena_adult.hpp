#pragma once

// [bof3:endings] Source: SCENA08..SCENA19 (emi/scenario/scena08..19/00 :: MyriaEndingChoice, NewGamePlusCarryover)
#include <bof3/story/data/scenario_program.hpp>

#include <vector>

namespace bof3::story {

// Retail Adult scenario overlay IDs (SCENA08..SCENA19).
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

inline constexpr u32 kAdultScenarioMinId = kScenarioIdAdultTimeskip;
inline constexpr u32 kAdultScenarioMaxId = kScenarioIdNewGamePlus;
inline constexpr usize kAdultScenarioCount = 12u;

// Retail SCENA15 Myria choice values (script_vars[0]).
inline constexpr u8 kMyriaChoiceUndecided = 0u;
inline constexpr u8 kMyriaChoiceAccept = 1u;
inline constexpr u8 kMyriaChoiceRefuse = 2u;

// Retail SCENA17 credits & clear-save constants (scena17_00.c).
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

// Adult scenario progression & ending flags.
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

// Advances the retail SCENA17 staff roll by one frame and emits glyph/logo sprites when an emitter is provided.
[[nodiscard]] bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter = nullptr);

// Builds a deterministic NewGame+ carry-over state from a completed clear save and resets story flags on the host.
[[nodiscard]] NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover);

// Registers all 12 Adult scenario programs (SCENA08..SCENA19) in ProgramRegistry<ScenarioProgram>.
void RegisterAdultScenarios(ProgramRegistry<ScenarioProgram>& registry);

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
