#pragma once

#include <engine/core/scalars.hpp>

#include <algorithm>
#include <span>

namespace bof3::assets::import {

using core::byte;
using core::u8;
using core::usize;

inline constexpr usize kFieldGridBytes = 5000;
inline constexpr usize kCellsPerByte = 2;
inline constexpr byte kLowNibbleMask{0x0F};

// External pack overlays may rewrite only the high-nibble-first grid cells inside a
// 5000-byte field grid; unused tail bytes and an odd trailing low nibble stay intact.
[[nodiscard]] inline bool ValidFieldGrid(std::span<const byte> original, std::span<const byte> candidate, u8 width,
                                         u8 height) noexcept {
    const auto cells = static_cast<usize>(width) * height;
    if (original.size() != kFieldGridBytes || candidate.size() != kFieldGridBytes || cells == 0 ||
        cells > kCellsPerByte * kFieldGridBytes) {
        return false;
    }

    const auto tail = (cells + 1) / kCellsPerByte;
    if (!std::ranges::equal(original.subspan(tail), candidate.subspan(tail))) return false;
    if ((cells & 1u) == 0) return true;
    return (original[cells / kCellsPerByte] & kLowNibbleMask) == (candidate[cells / kCellsPerByte] & kLowNibbleMask);
}

} // namespace bof3::assets::import
