#pragma once

#include <foundation/base/scalars.hpp>

#include <span>

namespace bof3::legacy {

using foundation::scalars::byte;
using foundation::scalars::u8;
using foundation::scalars::usize;

// Copy only original destination operands into rows before setup_start. The load
// record and all bytes outside the table and setup stream must be unchanged.
[[nodiscard]] bool apply_exit_changes(std::span<byte> original, std::span<const byte> candidate, usize setup_start,
                                      usize area_load, u8 width, u8 height) noexcept;

} // namespace bof3::legacy
