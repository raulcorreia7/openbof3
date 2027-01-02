#pragma once

#include <bof3/data/field_atlas.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <sdk/game_api.hpp>
#include <span>

namespace bof3::visuals {
using ::core::f32;
using ::core::u16;
using ::core::u8;
using ::core::usize;

// The same texture pages contain unrelated scenery in other fields.
// Only known atlas, page, palette, UV and blend combinations qualify.
enum class Lamp : u8 { Flame, Red, Cyan, Violet };
enum class FixtureMount : u8 { Surface, Hearth, Campfire, Candle, Sconce, CrystalCore, CrystalBody, CrystalFacet };
struct FixtureCell {
    u16 atlas, page, clut;
    u8 left, top, right, bottom;
    Lamp lamp;
    bool semi = false;
    FixtureMount mount = FixtureMount::Surface;
};

inline constexpr auto kFixtureCells = std::to_array<FixtureCell>({
    {SceneAtlasCamp, 0x3B, 0x78CF, 0, 80, 255, 111, Lamp::Flame, true, FixtureMount::Campfire},
    {SceneAtlasCamp, 0x9B, 0x7A40, 128, 216, 143, 255, Lamp::Flame, true},
    {SceneAtlasCamp, 0x97, 0x7980, 144, 96, 159, 127, Lamp::Flame},
    {SceneAtlasManor, 0x9B, 0x7A40, 64, 96, 80, 120, Lamp::Flame, true},
    {SceneAtlasManor, 0x99, 0x7A40, 64, 96, 79, 143, Lamp::Flame, false, FixtureMount::Sconce},
    {SceneAtlasHearth, 0x1B, 0x78C2, 0, 64, 255, 79, Lamp::Flame, false, FixtureMount::Hearth},
    {SceneAtlasHearth, 0x9B, 0x7AC0, 128, 232, 143, 255, Lamp::Flame, true, FixtureMount::Candle},
    {SceneAtlasHearth, 0x95, 0x7A00, 160, 224, 175, 239, Lamp::Flame},
    {SceneAtlasHearth, 0x99, 0x7A00, 96, 160, 127, 175, Lamp::Flame},
    {SceneAtlasHearth, 0x9B, 0x7B00, 128, 232, 143, 255, Lamp::Flame, true, FixtureMount::Candle},
    {SceneAtlasStation, 0x97, 0x79C0, 192, 112, 207, 127, Lamp::Red},
    {SceneAtlasStation, 0x97, 0x79C0, 0, 112, 15, 127, Lamp::Cyan},
    {SceneAtlasStation, 0x99, 0x7A80, 64, 16, 79, 47, Lamp::Cyan},
    {SceneAtlasWhelp, 0x1B, 0x78C7, 240, 8, 248, 31, Lamp::Flame},
    {SceneAtlasWhelp, 0x3B, 0x78C3, 0, 0, 223, 255, Lamp::Violet, true, FixtureMount::CrystalBody},
    {SceneAtlasWhelp, 0x3B, 0x78C4, 0, 0, 223, 255, Lamp::Violet, true, FixtureMount::CrystalFacet},
    {SceneAtlasWhelp, 0x3B, 0x78C5, 0, 0, 223, 255, Lamp::Violet, true, FixtureMount::CrystalFacet},
    {SceneAtlasPlant, 0xB5, 0x79C0, 0, 224, 47, 255, Lamp::Violet, true, FixtureMount::CrystalCore},
    {SceneAtlasWyndia, 0x97, 0x7A40, 80, 48, 95, 63, Lamp::Flame},
    {SceneAtlasTableLights, 0x1B, 0x78C2, 0, 64, 255, 79, Lamp::Flame, false, FixtureMount::Hearth},
    {SceneAtlasRelay, 0x97, 0x7980, 96, 32, 111, 47, Lamp::Red},
    {SceneAtlasOilLamp, 0x9B, 0x7A80, 128, 232, 143, 255, Lamp::Flame, true},
    {SceneAtlasForge, 0x99, 0x7A40, 192, 176, 223, 191, Lamp::Flame},
    {SceneAtlasForge, 0x1B, 0x78C2, 0, 64, 255, 79, Lamp::Flame, false, FixtureMount::Hearth},
    {SceneAtlasAngelTower, 0xB7, 0x7980, 0, 0, 255, 95, Lamp::Cyan, true},
});
static_assert(std::ranges::is_sorted(kFixtureCells, {}, &FixtureCell::atlas));

[[nodiscard]] constexpr std::span<const FixtureCell> FixtureCells(u16 atlas) noexcept {
    return std::ranges::equal_range(kFixtureCells, atlas, {}, &FixtureCell::atlas);
}

[[nodiscard]] constexpr bool HasWick(FixtureMount mount) noexcept {
    return mount == FixtureMount::Hearth || mount == FixtureMount::Campfire || mount == FixtureMount::Candle ||
           mount == FixtureMount::Sconce;
}

// A fire animates within one horizontal strip. A partial cell or a face spanning
// adjacent frames belongs to another surface even when it shares the palette.
[[nodiscard]] constexpr bool FixtureMatchesBounds(const FixtureCell& cell, f32 min_u, f32 min_v, f32 max_u,
                                                  f32 max_v) noexcept {
    const bool contained = min_u >= cell.left && max_u <= cell.right && min_v >= cell.top && max_v <= cell.bottom;
    if (!contained || min_u > max_u || min_v > max_v) return false;
    if (!HasWick(cell.mount)) return true;
    if (min_v != cell.top || max_v != cell.bottom) return false;
    if (cell.mount == FixtureMount::Candle || cell.mount == FixtureMount::Sconce)
        return min_u == cell.left && max_u == cell.right;
    constexpr u16 kFrameWidth = 32u;
    const auto start = static_cast<u16>(min_u);
    return min_u == start && start % kFrameWidth == 0u && max_u == min_u + kFrameWidth - 1.0f;
}

[[nodiscard]] constexpr f32 FixtureMountV(const FixtureCell& cell) noexcept {
    constexpr f32 kCandleWick = 0.196f;
    constexpr f32 kManorWick = 0.277f;
    if (cell.mount == FixtureMount::Candle) return kCandleWick;
    if (cell.mount == FixtureMount::Sconce) return kManorWick;
    return 0.5f;
}

// Radius is a fraction of viewport height. Each projection converts to its own world units.
[[nodiscard]] constexpr sdk::LocalLight FixtureProfile(Lamp lamp) noexcept {
    struct Profile {
        f32 radius, r, g, b, intensity;
    };
    constexpr auto kProfiles = std::to_array<Profile>({
        {.radius = 0.20f, .r = 1.0f, .g = 0.48f, .b = 0.12f, .intensity = 0.48f},
        {.radius = 0.11f, .r = 1.0f, .g = 0.15f, .b = 0.06f, .intensity = 0.22f},
        {.radius = 0.15f, .r = 0.23f, .g = 0.84f, .b = 0.96f, .intensity = 0.24f},
        {.radius = 0.072f, .r = 0.76f, .g = 0.35f, .b = 1.0f, .intensity = 0.018f},
    });
    const auto& p = kProfiles[static_cast<usize>(lamp)];
    sdk::LocalLight light{0, 0, 0, p.radius, p.r, p.g, p.b, p.intensity, 0u, 0u};
    light.priority = lamp == Lamp::Flame ? sdk::kLightPriorityPersistentWorld : sdk::kLightPrioritySecondaryAccent;
    light.flags = sdk::kLightFlagWorldSpace | (lamp == Lamp::Violet ? 0u : sdk::kLightFlagCastsShadow);
    return light;
}

} // namespace bof3::visuals
