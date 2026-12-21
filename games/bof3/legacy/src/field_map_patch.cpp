#include "field_map_patch.hpp"

#include <content/retail/area.hpp>
#include <foundation/base/scalars.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <span>

namespace bof3::legacy {
namespace {

using content::retail::MapLayout;
using foundation::scalars::u32;
using foundation::scalars::u8;
using foundation::scalars::usize;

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

bool known_code(u8 code) noexcept {
    return std::ranges::any_of(kKnownCodes,
                               [code](KnownCode range) { return code >= range.first && code <= range.last; });
}

bool same_preserved_layout(const MapLayout& a, const MapLayout& b) noexcept {
    return a.colors == b.colors && a.scroll_seat == b.scroll_seat && a.reserved == b.reserved && a.banks == b.banks &&
           a.lists == b.lists && a.objects == b.objects && a.cells == b.cells && a.code_padding == b.code_padding &&
           a.grid_padding == b.grid_padding;
}

// Matches TileField::Page/Tile and the rectangle/quad selector ranges.
bool valid_reference(const MapLayout& map, u32 word) noexcept {
    const usize page = (word >> 28u) & 3u;
    const u32 tile = word & 0xfffu;
    const u32 kind = tile >> 8u;
    if (kind == 0u) return true;
    if (kind <= 7u) return static_cast<usize>(tile & 0xffu) < map.banks[page].rectangles.size();
    return static_cast<usize>(tile & 0x7ffu) < map.banks[page].quads.size();
}

bool valid_parsed(const MapLayout& original, const MapLayout& candidate) noexcept {
    if (candidate.width != original.width || candidate.height != original.height ||
        candidate.descriptors.size() != original.descriptors.size() ||
        candidate.heights.empty() != original.heights.empty()) {
        return false;
    }
    for (usize cell = 0; cell < original.tiles.size(); ++cell) {
        const auto& before = original.tiles[cell];
        const auto& after = candidate.tiles[cell];
        if (after.code != before.code && !known_code(after.code)) return false;
        if (after.grid != before.grid && after.grid != 0u &&
            static_cast<usize>(after.grid) >= candidate.descriptors.size()) {
            return false;
        }
    }
    for (usize index = 0; index < original.descriptors.size(); ++index) {
        if (candidate.descriptors[index] != original.descriptors[index] &&
            !valid_reference(original, candidate.descriptors[index])) {
            return false;
        }
    }
    return same_preserved_layout(original, candidate);
}

} // namespace

bool valid_field_map(std::span<const byte> original, std::span<const byte> candidate) noexcept {
    try {
        const auto before = content::retail::parse_area(original);
        const auto after = content::retail::parse_area(candidate);
        return valid_parsed(before.layout(), after.layout());
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace bof3::legacy
