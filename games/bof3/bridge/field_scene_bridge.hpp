#pragma once

// Bridges bof3-decomp ordering-table buckets, field/battle scene environments,
// camera weather motion, painted-shadow rules, and primitive ownership hooks
// into games/bof3/runtime/gpu so VideoBridge classifies world vs overlay passes.

#include <engine/core/scalars.hpp>

#include "gpu/scene.h"
#include "gpu/video.h"

namespace bof3::bridge {

using ::core::i16;
using ::core::u16;
using ::core::u32;

// Palette entries holding a sprite's baked ground shadow. Renderers that cast
// real grounded shadows exclude these entries in enhanced mode only.
struct PaintedShadow {
    static constexpr i16 kAnyRow = -32768;

    psx::HiddenSlots slots{};
    i16 min_y = kAnyRow;

    bool operator==(const PaintedShadow&) const = default;
};

[[nodiscard]] PaintedShadow PaintedShadowFor(u16 sprite) noexcept;
[[nodiscard]] SceneEnvironment FieldRegion() noexcept;
[[nodiscard]] ::core::u8 FieldEnvironmentFlags(bool paused) noexcept;
[[nodiscard]] bool HasRecentFieldOwners() noexcept;

void InstallFieldSceneHooks() noexcept;
void ResetFieldSceneCaches() noexcept;

// HookSystem lifecycle callbacks wired in DecompGameHost::Init.
void FieldSceneBeginDecal(const void* cell, u32 scroll, u32 drift);
void FieldSceneBeginModel(const void* owner);
void FieldSceneBeginSprite(const void* actor);
void FieldSceneEndDraw();
void FieldSceneUIPanelBegin();
void FieldSceneUIPanelEnd();

} // namespace bof3::bridge
