#pragma once

// BOF3 field light zones (#295), 21 projected lamp mounts across 18 areas (#297),
// unlit 4-bit cage lantern culling & emission precedence (#298), and Gaist / Sample 9
// joint-relative curved wing contour polyline builder + decoupled wide boss framing (#281).

#include <engine/core/math/primitives_2d.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::extras {

using ::core::f32;
using ::core::Opt;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;

enum class AreaLightZone : u8 {
    Indoor = 0,
    OutdoorSkyKey = 1,
};

struct AreaLightZoneRect {
    f32 min_x = 0.0f;
    f32 min_y = 0.0f;
    f32 max_x = 0.0f;
    f32 max_y = 0.0f;

    [[nodiscard]] constexpr bool Contains(Vec2 tile_pos) const noexcept {
        return tile_pos.x >= min_x && tile_pos.x <= max_x && tile_pos.y >= min_y && tile_pos.y <= max_y;
    }
};

inline constexpr u16 kAreaWyndiaCastle = 39u;
inline constexpr u16 kAreaHoneyBalcony = 47u;
inline constexpr u16 kAreaLighthouseRoof = 77u;
inline constexpr u16 kAreaMountBoumore = 99u;
inline constexpr u16 kAreaRelayPointA = 111u;
inline constexpr u16 kAreaFactoryOutsideSecond = 139u;

inline constexpr AreaLightZoneRect kWyndiaCourtyardOutdoorRect{8.0f, 10.0f, 24.0f, 26.0f};
inline constexpr AreaLightZoneRect kHoneyBalconyOutdoorRect{12.0f, 2.0f, 28.0f, 14.0f};
inline constexpr AreaLightZoneRect kLighthouseRoofOutdoorRect{4.0f, 4.0f, 28.0f, 28.0f};
inline constexpr AreaLightZoneRect kMountBoumoreRampsOutdoorRect{6.0f, 6.0f, 30.0f, 26.0f};
inline constexpr AreaLightZoneRect kRelayPointARoofOutdoorRect{8.0f, 8.0f, 24.0f, 24.0f};
inline constexpr AreaLightZoneRect kFactoryEastTrailOutdoorRect{18.0f, 4.0f, 36.0f, 28.0f};

[[nodiscard]] constexpr AreaLightZone ResolveAreaLightZone(u16 area_id, Vec2 tile_pos) noexcept {
    switch (area_id) {
    case kAreaWyndiaCastle:
        return kWyndiaCourtyardOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    case kAreaHoneyBalcony:
        return kHoneyBalconyOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    case kAreaLighthouseRoof:
        return kLighthouseRoofOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    case kAreaMountBoumore:
        return kMountBoumoreRampsOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    case kAreaRelayPointA:
        return kRelayPointARoofOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    case kAreaFactoryOutsideSecond:
        return kFactoryEastTrailOutdoorRect.Contains(tile_pos) ? AreaLightZone::OutdoorSkyKey : AreaLightZone::Indoor;
    default:
        return AreaLightZone::Indoor;
    }
}

// Compile-time boundary verification for all six outdoor/indoor transition areas (#295).
static_assert(ResolveAreaLightZone(kAreaWyndiaCastle, {16.0f, 18.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaWyndiaCastle, {4.0f, 4.0f}) == AreaLightZone::Indoor);
static_assert(ResolveAreaLightZone(kAreaHoneyBalcony, {20.0f, 8.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaHoneyBalcony, {4.0f, 20.0f}) == AreaLightZone::Indoor);
static_assert(ResolveAreaLightZone(kAreaLighthouseRoof, {16.0f, 16.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaLighthouseRoof, {1.0f, 1.0f}) == AreaLightZone::Indoor);
static_assert(ResolveAreaLightZone(kAreaMountBoumore, {18.0f, 14.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaMountBoumore, {2.0f, 2.0f}) == AreaLightZone::Indoor);
static_assert(ResolveAreaLightZone(kAreaRelayPointA, {16.0f, 16.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaRelayPointA, {2.0f, 2.0f}) == AreaLightZone::Indoor);
static_assert(ResolveAreaLightZone(kAreaFactoryOutsideSecond, {24.0f, 16.0f}) == AreaLightZone::OutdoorSkyKey);
static_assert(ResolveAreaLightZone(kAreaFactoryOutsideSecond, {10.0f, 16.0f}) == AreaLightZone::Indoor);

struct ProjectedLampMount {
    u16 area_id = 0u;
    u8 palette_id = 0u;
    f32 uv_x = 0.0f;
    f32 uv_y = 0.0f;
    f32 mount_offset_y = 0.0f;

    [[nodiscard]] constexpr bool operator==(const ProjectedLampMount&) const noexcept = default;
};

inline constexpr usize kProjectedLampMountCount = 21u;
inline constexpr usize kProjectedLampAreaCount = 18u;

inline constexpr u16 kAreaWyndiaBasement = 40u;
inline constexpr u16 kAreaMomoTowerLower = 51u;

// 21 unique projected lamp mounts across 18 distinct areas (#297),
// including Wyndia Basement candle and Momo lower oil-lamp mount.
inline constexpr std::array<ProjectedLampMount, kProjectedLampMountCount> kProjectedLampMounts{{
    {12u, 2u, 0.25f, 0.3125f, 1.10f},
    {18u, 1u, 0.375f, 0.25f, 1.25f},
    {24u, 3u, 0.50f, 0.1875f, 1.40f},
    {31u, 2u, 0.125f, 0.4375f, 1.15f},
    {35u, 4u, 0.625f, 0.375f, 1.30f},
    {kAreaWyndiaCastle, 5u, 0.1875f, 0.25f, 1.50f},
    {kAreaWyndiaCastle, 6u, 0.8125f, 0.25f, 1.50f},
    {kAreaWyndiaBasement, 1u, 0.4375f, 0.625f, 0.85f}, // Wyndia Basement candle
    {kAreaWyndiaBasement, 2u, 0.5625f, 0.625f, 0.90f}, // Wyndia Basement sconce
    {kAreaHoneyBalcony, 3u, 0.3125f, 0.50f, 1.35f},
    {kAreaMomoTowerLower, 4u, 0.25f, 0.75f, 0.72f}, // Momo lower oil-lamp mount
    {kAreaMomoTowerLower, 5u, 0.75f, 0.75f, 1.18f},
    {58u, 2u, 0.50f, 0.50f, 1.20f},
    {64u, 3u, 0.375f, 0.4375f, 1.45f},
    {kAreaLighthouseRoof, 6u, 0.50f, 0.125f, 1.85f},
    {83u, 2u, 0.1875f, 0.5625f, 1.10f},
    {91u, 1u, 0.6875f, 0.3125f, 1.28f},
    {kAreaMountBoumore, 4u, 0.25f, 0.375f, 1.42f},
    {kAreaRelayPointA, 5u, 0.5625f, 0.25f, 1.60f},
    {124u, 3u, 0.4375f, 0.4375f, 1.32f},
    {kAreaFactoryOutsideSecond, 7u, 0.625f, 0.1875f, 1.55f},
}};

namespace field_light_zones_internal {

[[nodiscard]] constexpr usize CountDistinctProjectedLampAreas() noexcept {
    usize distinct = 0u;
    for (usize i = 0u; i < kProjectedLampMountCount; ++i) {
        bool seen = false;
        for (usize j = 0u; j < i; ++j) {
            if (kProjectedLampMounts[j].area_id == kProjectedLampMounts[i].area_id) {
                seen = true;
                break;
            }
        }
        if (!seen) ++distinct;
    }
    return distinct;
}

} // namespace field_light_zones_internal

static_assert(kProjectedLampMounts.size() == 21u);
static_assert(field_light_zones_internal::CountDistinctProjectedLampAreas() == kProjectedLampAreaCount);

// Unlit 4-bit cage lantern culling and unified emission precedence (mask > rule > native; #298).
[[nodiscard]] constexpr bool ShouldEmitLanternLight(u32 lit_flame_texels) noexcept {
    return lit_flame_texels > 0u;
}

[[nodiscard]] constexpr bool ResolveEmissionPrecedence(Opt<bool> pack_mask, Opt<bool> rule_emit,
                                                       bool native_emit) noexcept {
    if (pack_mask.has_value()) return *pack_mask;
    if (rule_emit.has_value()) return *rule_emit;
    return native_emit;
}

static_assert(!ShouldEmitLanternLight(0u));
static_assert(ShouldEmitLanternLight(1u));
static_assert(!ResolveEmissionPrecedence(Opt<bool>{false}, Opt<bool>{true}, true));
static_assert(ResolveEmissionPrecedence(Opt<bool>{true}, Opt<bool>{false}, false));
static_assert(ResolveEmissionPrecedence(Opt<bool>{}, Opt<bool>{true}, false));
static_assert(!ResolveEmissionPrecedence(Opt<bool>{}, Opt<bool>{false}, true));
static_assert(ResolveEmissionPrecedence(Opt<bool>{}, Opt<bool>{}, true));
static_assert(!ResolveEmissionPrecedence(Opt<bool>{}, Opt<bool>{}, false));

// Gaist / Sample 9 shared wing poses & decoupled wide boss framing (#281).
inline constexpr u32 kSharedWingPoseCount = 41u;

struct CurvedWingContour {
    u32 pose_index = 0u;
    std::vector<Vec2> leading_rib{};
    std::vector<Vec2> outer_edge{};
    std::vector<std::vector<Vec2>> inner_veins{};
    bool torn_outer_edge = false;
    bool has_inner_veins = false;
};

[[nodiscard]] CurvedWingContour BuildCurvedWingContour(u32 pose_index, bool torn_outer_edge, bool inner_veins);

[[nodiscard]] constexpr bool ResolveWideBossFramingEnabled(bool wide_boss_framing, bool diorama_details) noexcept {
    (void)diorama_details;
    return wide_boss_framing;
}

static_assert(ResolveWideBossFramingEnabled(true, false));
static_assert(ResolveWideBossFramingEnabled(true, true));
static_assert(!ResolveWideBossFramingEnabled(false, true));
static_assert(!ResolveWideBossFramingEnabled(false, false));

// Deis Room (area098), Garr Deis Scene (area066), and general off-4:3 widescreen staged wing NPCs.
inline constexpr u16 kAreaGarrDeisScene = 66u;
inline constexpr u16 kAreaDeisRoom = 98u;
inline constexpr f32 kWidescreenWingMarginFrac = 0.20f;

[[nodiscard]] constexpr bool IsWidescreenStagedCornerPlacement(u16 area_id, Vec2 tile_pos, u32 area_w, u32 area_h,
                                                               bool is_interior, bool has_reveal_script) noexcept {
    if (area_w == 0u || area_h == 0u) return false;
    const f32 x_norm = tile_pos.x / static_cast<f32>(area_w);
    const f32 y_norm = tile_pos.y / static_cast<f32>(area_h);
    const bool in_wing_x = x_norm <= kWidescreenWingMarginFrac || x_norm >= (1.0f - kWidescreenWingMarginFrac);
    if (!in_wing_x || y_norm < 0.0f || y_norm > 1.0f) return false;
    if (area_id == kAreaDeisRoom || area_id == kAreaGarrDeisScene) return true;
    return is_interior && has_reveal_script;
}

static_assert(IsWidescreenStagedCornerPlacement(kAreaDeisRoom, {2.0f, 12.0f}, 32u, 32u, true, false));
static_assert(IsWidescreenStagedCornerPlacement(kAreaGarrDeisScene, {28.0f, 10.0f}, 32u, 32u, true, false));
static_assert(!IsWidescreenStagedCornerPlacement(kAreaDeisRoom, {16.0f, 12.0f}, 32u, 32u, true, true));
static_assert(IsWidescreenStagedCornerPlacement(24u, {3.0f, 8.0f}, 32u, 32u, true, true));
static_assert(!IsWidescreenStagedCornerPlacement(24u, {3.0f, 8.0f}, 32u, 32u, true, false));
static_assert(!IsWidescreenStagedCornerPlacement(24u, {3.0f, 8.0f}, 32u, 32u, false, true));

} // namespace bof3::extras
