#pragma once

#include <foundation/base/scalars.hpp>

#include <algorithm>
#include <span>

namespace bof3::legacy {

using foundation::scalars::byte;
using foundation::scalars::u8;
using foundation::scalars::usize;

inline constexpr usize kFieldGridBytes = 5000;

// Studio edits may rewrite only the high-nibble-first grid cells inside a
// 5000-byte field grid; unused tail bytes and an odd trailing low nibble stay intact.
[[nodiscard]] inline bool valid_field_grid(std::span<const byte> original, std::span<const byte> candidate, u8 width,
                                           u8 height) noexcept {
    const auto cells = static_cast<usize>(width) * height;
    if (original.size() != kFieldGridBytes || candidate.size() != kFieldGridBytes || cells == 0 ||
        cells > 2 * kFieldGridBytes) {
        return false;
    }

    const auto tail = (cells + 1) / 2;
    if (!std::ranges::equal(original.subspan(tail), candidate.subspan(tail))) return false;
    if ((cells & 1u) == 0) return true;
    return (original[cells / 2] & std::byte{0x0F}) == (candidate[cells / 2] & std::byte{0x0F});
}

} // namespace bof3::legacy
