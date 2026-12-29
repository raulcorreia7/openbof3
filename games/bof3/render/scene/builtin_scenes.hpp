#pragma once

// Concrete IScene wrappers for all built-in BOF3 scenes and SceneFactory registration.

#include "scene_stack.hpp"
#include "scene_states.hpp"

#include <memory>

namespace bof3 {
struct FieldMap;
} // namespace bof3

namespace bof3::scene {

// Registers all built-in BOF3 scene IDs with kBuiltinPackId and generation 0.
void RegisterBuiltinScenes(SceneFactory& factory);

// Factory helpers used by SceneHost::Enter* transitions to construct pre-configured built-in IScene nodes.
[[nodiscard]] std::unique_ptr<IScene> MakeTitleSceneNode(const sdk::HostServiceTable* services = nullptr);
void StartNewGame(SceneHost& host, StrView name, const ui::title::TitleConfigOptions& options);
void EnterEndingCredits(SceneHost& host, const sdk::HostServiceTable* services);
[[nodiscard]] bool WriteClearSave(SceneHost& host, u32 slot);
void RefreshSavedCards(const SceneHost& host, save::MemoryCardBrowser& browser, u32 offset);
[[nodiscard]] std::unique_ptr<IScene> MakeFieldSceneNode(FieldScene initial, const FieldMap* area, u32 area_index);
[[nodiscard]] std::unique_ptr<IScene> MakeBattleSceneNode(BattleScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeCampSceneNode(CampSceneState initial);
[[nodiscard]] std::unique_ptr<IScene> MakeMenuSceneNode(MenuScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeInnSceneNode(InnScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeShopSceneNode(ShopScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeWorldMapSceneNode(WorldMapScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeFishingSceneNode(FishingScene initial);
[[nodiscard]] std::unique_ptr<IScene> MakeFairyVillageSceneNode(FairyVillageScene initial);

// Extracts a pointer to the FieldScene state owned by a suspended FieldSceneNode (returns nullptr otherwise).
[[nodiscard]] const FieldScene* TryGetSuspendedField(const IScene* scene) noexcept;

} // namespace bof3::scene
