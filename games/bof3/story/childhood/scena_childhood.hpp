#pragma once

// [bof3:scena.childhood] Source: SCENA02..SCENA07 (emi/scenario/scena02..07/00 :: RegisterChildhoodScenarioPrograms)
#include <bof3/story/data/scenario_program.hpp>

namespace bof3::story {

inline constexpr u32 kScenarioIdMcNeilManor = 2u;
inline constexpr u32 kScenarioIdWyndia = 3u;
inline constexpr u32 kScenarioIdMomoTower = 4u;
inline constexpr u32 kScenarioIdContest = 5u;
inline constexpr u32 kScenarioIdRhapala = 6u;
inline constexpr u32 kScenarioIdAngelTower = 7u;
inline constexpr u32 kScenarioIdAdultMine = 8u;

inline constexpr u32 kChildhoodScenarioMinId = kScenarioIdMcNeilManor;
inline constexpr u32 kChildhoodScenarioMaxId = kScenarioIdAngelTower;
inline constexpr usize kChildhoodScenarioCount = 6u;

// SCENA02 flags (McNeil Manor infiltration, Amalgam, Balio & Sunder, Rei/Teepo split, Bunyan recovery).
inline constexpr u32 kFlagScena02ManorApproach = 0x0201u;
inline constexpr u32 kFlagScena02AmalgamDefeated = 0x0202u;
inline constexpr u32 kFlagScena02BalioSunderAmbush = 0x0203u;
inline constexpr u32 kFlagScena02ReiTeepoSplit = 0x0204u;
inline constexpr u32 kFlagScena02BunyanRecovered = 0x0205u;

// SCENA03 flags (Wyndia Castle escape, Nina joins, Hide-and-Seek, Catacombs, Mt. Boumore).
inline constexpr u32 kFlagScena03CastleEscaped = 0x0301u;
inline constexpr u32 kFlagScena03HideSeekCleared = 0x0302u;
inline constexpr u32 kFlagScena03CatacombsCleared = 0x0303u;
inline constexpr u32 kFlagScena03BoumoreCrossed = 0x0304u;

// SCENA04 flags (Momo's Tower trap floor, Rocket launch, Dump Mutant, Plant Peco birth).
inline constexpr u32 kFlagScena04TowerEntered = 0x0401u;
inline constexpr u32 kFlagScena04RocketLaunched = 0x0402u;
inline constexpr u32 kFlagScena04MutantDefeated = 0x0403u;
inline constexpr u32 kFlagScena04PecoBorn = 0x0404u;

// SCENA05 flags (Contest of Champions prelims, Emitai, Garr joins, Maekyss Gorge Stallion).
inline constexpr u32 kFlagScena05PrelimsCleared = 0x0501u;
inline constexpr u32 kFlagScena05EmitaiDefeated = 0x0502u;
inline constexpr u32 kFlagScena05GarrJoined = 0x0503u;
inline constexpr u32 kFlagScena05StallionDefeated = 0x0504u;

// SCENA06 flags (Rhapala Checkpoint, Beyd duel, Lighthouse beacon & Gazer, Mt. Zublo Gisshan).
inline constexpr u32 kFlagScena06BeydCleared = 0x0601u;
inline constexpr u32 kFlagScena06BeaconLit = 0x0602u;
inline constexpr u32 kFlagScena06GazerDefeated = 0x0603u;
inline constexpr u32 kFlagScena06ZubloCleared = 0x0604u;

// SCENA07 flags (Urkan Tapa, Tidal Caves Dolphin, Angel Tower door, Garr duel & timeskip).
inline constexpr u32 kFlagScena07UrkanCleared = 0x0701u;
inline constexpr u32 kFlagScena07DolphinDefeated = 0x0702u;
inline constexpr u32 kFlagScena07TowerDoorOpened = 0x0703u;
inline constexpr u32 kFlagScena07ChildhoodComplete = 0x0704u;

// Registers all 6 Childhood scenario programs (SCENA02..SCENA07) in ProgramRegistry<ScenarioProgram>.
void RegisterChildhoodScenarios(ProgramRegistry<ScenarioProgram>& registry);

[[nodiscard]] ScenarioProgram MakeScena02Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena03Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena04Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena05Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena06Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena07Program() noexcept;

} // namespace bof3::story
