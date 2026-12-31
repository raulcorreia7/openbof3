#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <cstdint>

namespace psx {

inline constexpr u32 kDecimalBase = 10;
inline constexpr unsigned kBcdHighShift = 4U;
inline constexpr u32 kBcdLowMask = 0x0FU;

// Canonical CD-ROM Mode-2 / XA sector layout constants shared across console/cdrom.
inline constexpr u32 kFramesPerSecond = 75U;
inline constexpr u32 kSecondsPerMinute = 60U;
inline constexpr u8 kMode2 = 2U;
inline constexpr usize kXaFileOffset = 16U;
inline constexpr usize kXaChannelOffset = 17U;
inline constexpr usize kXaSubmodeOffset = 18U;
inline constexpr usize kXaUserOffset = 24U;
inline constexpr u8 kXaSubmodeAudio = 0x04U;

[[nodiscard]] inline constexpr u8 ToBcd(u32 value) noexcept {
    return static_cast<u8>(((value / kDecimalBase) << kBcdHighShift) | (value % kDecimalBase));
}

[[nodiscard]] inline constexpr u32 FromBcd(u8 bcd) noexcept {
    return (static_cast<u32>(bcd >> kBcdHighShift) * kDecimalBase) + static_cast<u32>(bcd & kBcdLowMask);
}

} // namespace psx
