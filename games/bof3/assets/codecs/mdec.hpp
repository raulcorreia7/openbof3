#pragma once

#include <engine/core/types.hpp>

#include <expected>
#include <string_view>

namespace bof3::assets::codecs::mdec {

inline constexpr ::core::usize kRgbChannels = 3u;
inline constexpr ::core::usize kRgbaChannels = 4u;
inline constexpr ::core::usize kHeaderBytes = 8u;

// Bit-accurate PS1 MDEC v2/v3 frame decoder (MPEG-1 AC VLC + exact hardware integer IDCT +
// YCbCr->RGB color space conversion). Zero heap allocations.
[[nodiscard]] std::expected<void, std::string_view>
DecodeFrame(::core::ByteSpan bitstream, ::core::u16 width, ::core::u16 height, ::core::MutByteSpan out_rgba) noexcept;

[[nodiscard]] std::expected<void, std::string_view> DecodeFrameRgb24(::core::ByteSpan bitstream, ::core::u16 width,
                                                                     ::core::u16 height,
                                                                     ::core::MutByteSpan out_rgb) noexcept;

} // namespace bof3::assets::codecs::mdec
