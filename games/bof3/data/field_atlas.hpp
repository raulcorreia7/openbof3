#pragma once
#include <engine/core/scalars.hpp>

#include <array>
#include <initializer_list>

// Field atlases share texture pages, palettes and cell coordinates. The
// active family selects native sources without granting light to other maps.
enum {
    SceneAtlasCommon = 0,
    SceneAtlasCamp = 1,
    SceneAtlasManor = 2,
    SceneAtlasHearth = 3,
    SceneAtlasMagma = 4,
    SceneAtlasStation = 5,
    SceneAtlasDream = 6,
    SceneAtlasWhelp = 7,
    SceneAtlasVolcano = 8,
    SceneAtlasMarket = 9,
    SceneAtlasLock = 10,
    SceneAtlasBridge = 11,
    SceneAtlasTidal = 12,
    SceneAtlasSanctuary = 13,
    SceneAtlasPlant = 14,
    SceneAtlasWyndia = 15,
    SceneAtlasTableLights = 16,
    SceneAtlasRelay = 17,
    SceneAtlasOilLamp = 18,
    SceneAtlasForge = 19,
    SceneAtlasAngelTower = 20,
    SceneAtlasCount
};

namespace bof3::visuals {
using ::core::u16;
using ::core::usize;

// Retail AREA###.EMI numbers. Regional exceptions (camp and the exterior
// of Angel Tower) are resolved by the caller when that state is available.
inline constexpr auto kFieldLightAtlases = [] {
    std::array<u16, 200> atlases{};
    auto set = [&atlases](std::initializer_list<usize> areas, u16 atlas) {
        for (const usize area : areas) atlases[area] = atlas;
    };
    atlases[27] = SceneAtlasManor;
    atlases[49] = SceneAtlasPlant;
    set({37, 39, 46, 62, 69, 99, 114, 130, 150, 155}, SceneAtlasTableLights);
    atlases[48] = SceneAtlasOilLamp;
    set({59, 112, 116, 145, 146}, SceneAtlasRelay);
    set({41, 100}, SceneAtlasWyndia);
    set({0, 7, 5, 10, 11, 12, 36, 66}, SceneAtlasHearth);
    atlases[120] = SceneAtlasForge;
    set({83, 84, 85}, SceneAtlasAngelTower);
    set({52, 78, 79, 80, 81}, SceneAtlasMagma);
    set({167, 168, 169, 170, 171, 173, 174, 197, 198}, SceneAtlasStation);
    atlases[190] = SceneAtlasSanctuary;
    set({141, 142}, SceneAtlasDream);
    set({4, 2, 24, 32, 34, 108, 109}, SceneAtlasWhelp);
    set({102, 103}, SceneAtlasVolcano);
    atlases[21] = SceneAtlasMarket;
    set({147, 148, 157}, SceneAtlasLock);
    set({135, 188, 134, 136, 137}, SceneAtlasBridge);
    set({105, 106, 107}, SceneAtlasTidal);
    return atlases;
}();

[[nodiscard]] constexpr u16 FieldAtlas(usize area) noexcept {
    return area < kFieldLightAtlases.size() ? kFieldLightAtlases[area] : static_cast<u16>(SceneAtlasCommon);
}

// Native field pages and CLUTs before the 16x16 tile bake. The sea shares its
// page with docks and scenery, so identify the animated rectangles within each area.
struct SeaSheet {
    u16 page, palette;
    u16 left, top, right, bottom;
};

inline constexpr auto kSeaSheets = [] {
    std::array<SeaSheet, kFieldLightAtlases.size()> sheets{};
    const auto set = [&](std::initializer_list<usize> areas, SeaSheet sheet) {
        for (usize area : areas) sheets[area] = sheet;
    };
    set({57, 92}, {0x97, 3, 192, 0, 255, 31});
    sheets[60] = {0x95, 1, 224, 0, 255, 31};
    sheets[65] = {0x99, 10, 16, 0, 47, 31};
    set({87, 88, 121}, {0x99, 7, 16, 0, 47, 31});
    sheets[94] = {0x99, 6, 0, 80, 31, 111};
    set({100, 101, 130}, {0x97, 2, 0, 80, 31, 111});
    sheets[104] = {0x95, 1, 16, 0, 79, 31};
    set({126, 133}, {0x97, 2, 0, 224, 31, 255});
    sheets[128] = {0x97, 4, 192, 192, 223, 223};
    set({131, 187}, {0x97, 1, 0, 128, 31, 255});
    set({132, 134}, {0x97, 2, 0, 128, 31, 255});
    sheets[151] = {0x99, 6, 16, 0, 47, 31};
    return sheets;
}();

[[nodiscard]] constexpr bool FieldWater(usize area, u16 page, u16 clut, bool semi, f32 u, f32 v) noexcept {
    // Rivers, pools and fountains use strip six of the four-bit quarter-additive sheet.
    constexpr u16 kPaletteBase = 483u << 6u;
    if (semi && (page == 0x7bu || page == 0x77u) && clut == kPaletteBase + 6u) return true;
    if (area >= kSeaSheets.size()) return false;
    const auto& sheet = kSeaSheets[area];
    if (!sheet.page || page != sheet.page) return false;
    const auto row = [clut](u16 index) { return clut == kPaletteBase + (index << 6u); };
    if ((area == 87 || area == 88 || area == 121) && row(10)) return u >= 128 && u < 208 && v < 32;
    if (!row(sheet.palette)) return false;
    // The wake rides on top of the opaque deck-level waves.
    if (semi) return (area >= 131 && area <= 134) || area == 187;
    if (area == 104 && v >= 128 && v < 160) return true;
    return u >= sheet.left && u <= sheet.right && v >= sheet.top && v <= sheet.bottom;
}
} // namespace bof3::visuals
