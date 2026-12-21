#pragma once

#include <foundation/base/scalars.hpp>

#include <span>

namespace bof3::legacy {

using foundation::scalars::byte;

// Fixed-layout campaign maps allow cell, terrain, height and tile descriptor edits.
[[nodiscard]] bool valid_field_map(std::span<const byte> original, std::span<const byte> candidate) noexcept;

} // namespace bof3::legacy
