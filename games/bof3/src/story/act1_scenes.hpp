#pragma once

#include "story/scene_runner.hpp"

namespace bof3 {

// Retail area IDs for Act 1 (SCENA00 & SCENA01).
inline constexpr u32 kAreaMcNeil = 0u;
inline constexpr u32 kAreaDaunaMineWorker = 2u;
inline constexpr u32 kAreaCedarWoodsHouse = 5u;
inline constexpr u32 kAreaCedarWoodsRyuFound = 6u;
inline constexpr u32 kAreaMcNeilBeforeNue = 7u;
inline constexpr u32 kAreaCedarWoodsBunyanBeforeNue = 8u;
inline constexpr u32 kAreaFarm = 13u;
inline constexpr u32 kAreaFarmBeforeNue = 14u;
inline constexpr u32 kAreaMcNeilManorArea = 15u;
inline constexpr u32 kAreaNueCave = 22u;
inline constexpr u32 kAreaMountGlaus = 23u;
inline constexpr u32 kAreaDaunaMineWhelp = 24u;
inline constexpr u32 kAreaTitleIntroTrain = 31u;

// Builds SCENA00: Dauna Mine whelp awakening, Gary & Mogu battle, miner escape, train capture, and cage breakout.
[[nodiscard]] const SceneGraph& DaunaMineWhelpScene() noexcept;

// Builds SCENA01 part 1: Cedar Woods discovery, cabin dream flash, morning wake, and Rei/Teepo party assembly.
[[nodiscard]] const SceneGraph& CedarWoodsCabinScene() noexcept;

// Builds SCENA01 part 2: Bunyan's hut lockpick branch, Nue/Yraall ambush, McNeil arrival, plate award, and manor exit.
[[nodiscard]] const SceneGraph& CedarMcNeilArcScene() noexcept;

// Returns all Act 1 structured scene graphs.
[[nodiscard]] Span<const SceneGraph* const> AllAct1Scenes() noexcept;

// Looks up an Act 1 scene graph by its stable StrID.
[[nodiscard]] const SceneGraph* FindAct1Scene(core::StrID scene_id) noexcept;

} // namespace bof3
