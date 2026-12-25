#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::byte;
using ::core::u8;
using ::core::usize;
inline constexpr usize kXaRawHeaderBytes = 16u;
inline constexpr usize kXaSectorSizeBytes = 2336u;
inline constexpr usize kXaRawSectorSizeBytes = 2352u;

// Extracted Mode 2 sector (2336-byte subheader+payload, with optional 16-byte raw CD sync/header).
struct XaSector {
    const u8 file, channel, submode, coding;
    const std::array<std::byte, 2328> data;
    std::optional<std::array<std::byte, kXaRawHeaderBytes>> raw_header{};
};

[[nodiscard]] bool HasRawCdSyncPrefix(std::span<const std::byte> bytes) noexcept;
XaSector ParseXa(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeXa(const XaSector& sector);

} // namespace bof3::assets::formats
