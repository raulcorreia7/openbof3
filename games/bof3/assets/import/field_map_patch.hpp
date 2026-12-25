#pragma once

#include <engine/core/scalars.hpp>

#include <span>

namespace bof3::assets::import {

using core::byte;

// Fixed-layout campaign maps allow cell, terrain, height and tile descriptor edits.
[[nodiscard]] bool ValidFieldMap(std::span<const byte> original, std::span<const byte> candidate) noexcept;

} // namespace bof3::assets::import
