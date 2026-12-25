#pragma once

#include <bof3/assets/schema/types.hpp>

#include <array>

namespace bof3::domain::battle::levelup_formats {

inline constexpr usize kGainFormatSize = 4u;
inline constexpr usize kDropFormatSize = 8u;

inline constexpr std::array<char, kGainFormatSize> kGainFormat{'%', 'd', '\0', '\0'};
inline constexpr std::array<char, kGainFormatSize> kExpFormat{'%', '6', 'd', '\0'};
inline constexpr std::array<char, kGainFormatSize> kLevelFormat{'%', '2', 'd', '\0'};
inline constexpr std::array<char, kGainFormatSize> kZennyFormat{'%', '7', 'd', '\0'};
inline constexpr std::array<char, kDropFormatSize> kDropFormat{'*', '%', '2', 'd', '\0', '\x1D', '\0', '\0'};

} // namespace bof3::domain::battle::levelup_formats
