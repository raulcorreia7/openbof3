#pragma once

#include "game_state.hpp"

#include <vector>

namespace bof3::detail {

inline constexpr u32 kRepeatDelayFrames = 12u;
inline constexpr u32 kRepeatIntervalFrames = 3u;
inline constexpr u32 kRepeatButtonsMask =
    openbof::kInputUp | openbof::kInputDown | openbof::kInputLeft | openbof::kInputRight;
inline constexpr u32 kStateMagic = 0x33464F42u;
inline constexpr u64 kUiTextureBaseId = 0x200000ULL;
inline constexpr u32 kDefaultViewportWidth = 1280u;
inline constexpr u32 kDefaultViewportHeight = 720u;
inline constexpr u32 kDefaultSaveSlot = 1u;

[[nodiscard]] openbof::ColorRGBA ToEngineColor(Vec4 c) noexcept;
[[nodiscard]] WindowSkin ActiveSkin(const SessionConfig& cfg) noexcept;
[[nodiscard]] StrView LookupCanonicalSlug(u32 character_id, StrView fallback) noexcept;

void EnterFieldArea(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 area_index,
                    Opt<Vec2> explicit_spawn = {});

[[nodiscard]] bool StartBattleFromField(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                        u32 encounter_slot, bool scripted, bool preemptive, bool ambush);

bool SaveCurrentSlot(GameContext& ctx, Game::ScreenState& scr, const entt::registry& reg, u32 slot = kDefaultSaveSlot);
bool LoadCurrentSlot(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 slot = kDefaultSaveSlot);

void LoadVfsModPacks(const openbof::HostServiceTable* services, GameContext& ctx, Game::ScreenState& scr);
void RefreshCookedVfsServices(GameContext& ctx, const openbof::HostServiceTable* services) noexcept;

[[nodiscard]] Opt<GameMode> StepOpeningModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                             u32 repeated, u32 pressed);
[[nodiscard]] Opt<GameMode> StepFieldMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                          u32 pressed);
[[nodiscard]] Opt<GameMode> StepDialogueMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                             u32 repeated, u32 pressed);
[[nodiscard]] Opt<GameMode> StepBattleMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                           u32 repeated, u32 pressed);
[[nodiscard]] Opt<GameMode> StepMenuAndServiceModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                                                    f64 dt, u32 repeated, u32 pressed);
[[nodiscard]] Opt<GameMode> StepMinigameModes(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                              u32 pressed);
[[nodiscard]] Opt<GameMode> StepWorldMapMode(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, f64 dt,
                                             u32 pressed);

void ExtractOpeningScene(const openbof::HostServiceTable* services, const GameContext& ctx, Game::ScreenState& scr,
                         f32 ratio);
void ExtractFieldScene(const openbof::HostServiceTable* services, const sim::SimWorld& world, const GameContext& ctx,
                       Game::ScreenState& scr);
void ExtractBattleScene(const openbof::HostServiceTable* services, sim::SimWorld& world, GameContext& ctx,
                        Game::ScreenState& scr, WindowSkin skin, const ViewportCanvas& canvas);
void ExtractServiceScene(const openbof::HostServiceTable* services, sim::SimWorld& world, GameContext& ctx,
                         Game::ScreenState& scr, WindowSkin skin, const ViewportCanvas& canvas);
void ExtractMinigameScene(const openbof::HostServiceTable* services, const GameContext& ctx, Game::ScreenState& scr,
                          f32 ratio);

void EmitCanvas2D(const openbof::HostServiceTable* services, const ChromeDrawBuffer& chrome,
                  std::vector<openbof::Quad2D>& quads, std::vector<openbof::Label2D>& labels,
                  std::vector<openbof::SpriteDraw>& sprites);
void EmitHud(const openbof::HostServiceTable* services, const GameContext& ctx, const Game::ScreenState& scr);
void PopulateHudExtras(const entt::registry& reg, const GameContext& ctx, const Game::ScreenState& scr,
                       ui::HudExtras& extras);
void RenderEnhancedOverlay(const ui::EnhancedOverlay& overlay, ChromeDrawBuffer& chrome, WindowSkin skin,
                           const ViewportCanvas& canvas);

} // namespace bof3::detail
