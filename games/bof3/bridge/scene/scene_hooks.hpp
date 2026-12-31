#pragma once

// PSX GPU ordering-table bucket, world-end, clip, and primitive ownership hooks
// wired into games/bof3/runtime/gpu so VideoBridge classifies world vs overlay
// passes, camera weather motion, and battle combatant visual anchors.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include "games/bof3/bridge/scene/aura_catalog.hpp"

namespace bof3::bridge {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::u32;
using ::core::u8;

struct BattleAuraAnchor {
    u32 owner_key = 0u;
    u32 stable_identity = 0u;
    i16 screen_x = 0;
    i16 screen_y = 0;
    f32 view_z = 0.0f;
    u32 rgb24 = 0u;
    f32 intensity = 0.0f;
    f32 secondary_strength = 0.0f;
    u8 kind = 0u;
    u8 is_enemy = 0u;
    u8 slot = 0u;
    TailoredAuraBuildInput pose{};
};

[[nodiscard]] ::core::Span<const BattleAuraAnchor> CurrentBattleAuraAnchors() noexcept;
[[nodiscard]] bool HasRecentFieldOwners() noexcept;
[[nodiscard]] f32 CurrentFieldCameraPitchRad() noexcept;

void InstallFieldSceneHooks() noexcept;
void ResetFieldSceneCaches() noexcept;

// HookSystem lifecycle callbacks wired in DecompGameHost::Init.
[[nodiscard]] i32 FieldSceneViewportLeft() noexcept;
[[nodiscard]] i32 FieldSceneViewportRight() noexcept;
[[nodiscard]] i32 FieldSceneRingInset(i32 inset) noexcept;
[[nodiscard]] i32 FieldSceneWorldMapCloudDepth(i32 otz, i32 cue) noexcept;
void FieldSceneFixedEnemyCard(i32* x, i32* y) noexcept;
[[nodiscard]] i32 FieldSceneWrapPartyPanel(i16* x, i16* y, i16* last_x, i16* last_y) noexcept;
void FieldSceneBeginDecal(const void* cell, u32 scroll, u32 drift);
void FieldSceneBeginModel(const void* owner);
void FieldSceneBeginSprite(const void* actor);
void FieldSceneEndDraw();
void FieldSceneUIPanelBegin();
void FieldSceneUIPanelEnd();

} // namespace bof3::bridge
