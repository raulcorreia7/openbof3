#pragma once

#include <engine/base/scalars.hpp>

#include <span>

namespace bof3::importer {

using core::byte;

// Fixed-layout campaign maps allow cell, terrain, height and tile descriptor edits.
[[nodiscard]] bool valid_field_map(std::span<const byte> original, std::span<const byte> candidate) noexcept;

} // namespace bof3::importer
