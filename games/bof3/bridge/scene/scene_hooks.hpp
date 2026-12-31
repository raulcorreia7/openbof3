#pragma once

// PSX GPU ordering-table bucket, world-end, clip, and primitive ownership hooks
// wired into games/bof3/runtime/gpu so VideoBridge classifies world vs overlay
// passes, camera weather motion, and battle combatant visual anchors.

#include <engine/core/scalars.hpp>

namespace bof3::bridge {

using ::core::i16;
using ::core::i32;
using ::core::u32;

[[nodiscard]] bool HasRecentFieldOwners() noexcept;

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
