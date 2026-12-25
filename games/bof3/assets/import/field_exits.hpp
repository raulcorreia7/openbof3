#pragma once

#include <engine/core/scalars.hpp>

#include <span>

namespace bof3::assets::import {

using core::byte;
using core::u8;
using core::usize;

// Copy only original destination operands into rows before setup_start. The load
// record and all bytes outside the table and setup stream must be unchanged.
[[nodiscard]] bool ApplyExitChanges(std::span<byte> original, std::span<const byte> candidate, usize setup_start,
                                    usize area_load, u8 width, u8 height) noexcept;

} // namespace bof3::assets::import
