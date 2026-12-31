#pragma once

// Static and per-area scene classification for bof3-decomp:
// painted ground-shadow palette masks, area lighting regions/atlases,
// environment flags, and shared VisualDiagnosticsConfig / WindMode PODs
// consumed by both VideoBridge (scene_emitter) and DevBridge without coupling
// video/ to host/.

#include <engine/core/scalars.hpp>

#include "gpu/scene.h"
#include "gpu/video.h"

#include <span>

namespace bof3::bridge {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kAuthenticBossCount = 35u;

enum class WindMode : u8 {
    Off = 0u,
    On = 1u,
    Reduced = 2u,
};

// Shared rendering diagnostics config forwarded to VideoBridge without coupling video/ to host/.
struct VisualDiagnosticsConfig {
    bool vanilla = false;
    bool shadows_enabled = true;
    bool ao_enabled = true;
    bool reflections_enabled = true;
    bool lighting_enabled = true;
    bool sprite_extensions_enabled = true;
    bool debug_normals = false;
    bool debug_depth = false;
    bool debug_ao = false;
    bool debug_shadow = false;
    u8 occlusion_mode = 1u;         // 0=Off..7=Contour (matches light_ao_shadow.frag)
    f32 occlusion_strength = 0.65f; // [0..1] rim intensity
    f32 occlusion_softness = 0.50f; // [0..1] edge softness
    WindMode wind_mode = WindMode::On;

    bool operator==(const VisualDiagnosticsConfig&) const noexcept = default;
};

// Palette entries holding a sprite's baked ground shadow. Renderers that cast
// real grounded shadows exclude these entries in enhanced mode only.
struct PaintedShadow {
    static constexpr i16 kAnyRow = -32768;

    psx::HiddenSlots slots{};
    i16 min_y = kAnyRow;

    bool operator==(const PaintedShadow&) const = default;
};

inline constexpr PaintedShadow kDefaultPaintedShadow{.slots = {31u, 31u}};

[[nodiscard]] PaintedShadow PaintedShadowFor(u16 sprite) noexcept;
[[nodiscard]] SceneEnvironment FieldRegion() noexcept;
[[nodiscard]] u8 FieldEnvironmentFlags(bool paused) noexcept;
[[nodiscard]] u16 FieldLightAtlas(i32 area, SceneEnvironment region) noexcept;
[[nodiscard]] std::span<const u16> CanonicalBossEncounterIds() noexcept;
[[nodiscard]] u32 CanonicalBossEncounterAt(u32 boss_index) noexcept;
[[nodiscard]] bool IsBossEncounterId(u32 encounter_id) noexcept;

} // namespace bof3::bridge
