#include "field_map_patch.hpp"

#include <bof3/assets/formats/area.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <span>

namespace bof3::assets::import {
namespace {

using bof3::assets::formats::MapLayout;
using core::u32;
using core::u8;
using core::usize;

struct KnownCode {
    u8 first;
    u8 last;
};

// bof3-formats map/codes.rs MEANINGS: every terrain code a retail reader tests.
constexpr std::array<KnownCode, 20> kKnownCodes{{
    {0x00, 0x00}, {0x10, 0x10}, {0x11, 0x11}, {0x20, 0x2f}, {0x30, 0x30}, {0x50, 0x55}, {0x70, 0x7f},
    {0x80, 0x88}, {0xa0, 0xa0}, {0xa1, 0xa1}, {0xa2, 0xa3}, {0xa4, 0xa4}, {0xa6, 0xa6}, {0xa7, 0xa7},
    {0xae, 0xae}, {0xaf, 0xaf}, {0xb0, 0xb8}, {0xc0, 0xc0}, {0xf0, 0xf0}, {0xfd, 0xfd},
}};

bool IsKnownCode(u8 code) noexcept {
    return std::ranges::any_of(kKnownCodes,
                               [code](KnownCode range) { return code >= range.first && code <= range.last; });
}

bool SamePreservedLayout(const MapLayout& a, const MapLayout& b) noexcept {
    return a.colors == b.colors && a.scroll_seat == b.scroll_seat && a.reserved == b.reserved && a.banks == b.banks &&
           a.lists == b.lists && a.objects == b.objects && a.cells == b.cells && a.code_padding == b.code_padding &&
           a.grid_padding == b.grid_padding;
}

constexpr u32 kPageShift = 28u;
constexpr u32 kPageMask = 3u;
constexpr u32 kTileMask = 0xfffu;
constexpr u32 kTileKindShift = 8u;
constexpr u32 kMaxRectKind = 7u;
constexpr u32 kRectIndexMask = 0xffu;
constexpr u32 kQuadIndexMask = 0x7ffu;

// Matches TileField::Page/Tile and the rectangle/quad selector ranges.
bool ValidReference(const MapLayout& map, u32 word) noexcept {
    const usize page = (word >> kPageShift) & kPageMask;
    const u32 tile = word & kTileMask;
    const u32 kind = tile >> kTileKindShift;
    if (kind == 0u) return true;
    if (kind <= kMaxRectKind) return static_cast<usize>(tile & kRectIndexMask) < map.banks[page].rectangles.size();
    return static_cast<usize>(tile & kQuadIndexMask) < map.banks[page].quads.size();
}

bool ValidParsed(const MapLayout& original, const MapLayout& candidate) noexcept {
    if (candidate.width != original.width || candidate.height != original.height ||
        candidate.descriptors.size() != original.descriptors.size() ||
        candidate.heights.empty() != original.heights.empty()) {
        return false;
    }
    for (usize cell = 0; cell < original.tiles.size(); ++cell) {
        const auto& before = original.tiles[cell];
        const auto& after = candidate.tiles[cell];
        if (after.code != before.code && !IsKnownCode(after.code)) return false;
        if (after.grid != before.grid && after.grid != 0u &&
            static_cast<usize>(after.grid) >= candidate.descriptors.size()) {
            return false;
        }
    }
    for (usize index = 0; index < original.descriptors.size(); ++index) {
        if (candidate.descriptors[index] != original.descriptors[index] &&
            !ValidReference(original, candidate.descriptors[index])) {
            return false;
        }
    }
    return SamePreservedLayout(original, candidate);
}

} // namespace

bool ValidFieldMap(std::span<const byte> original, std::span<const byte> candidate) noexcept {
    try {
        const auto before = bof3::assets::formats::ParseArea(original);
        const auto after = bof3::assets::formats::ParseArea(candidate);
        return ValidParsed(before.Layout(), after.Layout());
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace bof3::assets::import
