#pragma once

// Concrete built-in scene state variant composed from world and battle scene state headers.

#include "scene_states_battle.hpp"
#include "scene_states_world.hpp"

#include <variant>

namespace bof3::scene {

using SceneVariant = std::variant<TitleScene, FieldScene, BattleScene, CampSceneState, MenuScene, InnScene, ShopScene,
                                  WorldMapScene, FishingScene, FairyVillageScene, CustomScenePlaceholder>;

} // namespace bof3::scene
