#pragma once

#include <bof3/types.hpp>

#include <array>

namespace bof3::importer::mdec_detail {

inline constexpr usize kRgbChannels = 3u;
inline constexpr usize kRgbaChannels = 4u;
inline constexpr usize kBlockDim = 8u;
inline constexpr usize kBlockSize = kBlockDim * kBlockDim;
inline constexpr usize kMacroblockDim = 16u;
inline constexpr usize kMacroblockMask = kMacroblockDim - 1u;
inline constexpr usize kBlockIndexMask = kBlockDim - 1u;
inline constexpr usize kLumaBlocksPerMb = 4u;
inline constexpr usize kHeaderBytes = 8u;
inline constexpr usize kQscaleOffset = 4u;
inline constexpr usize kVersionOffset = 6u;
inline constexpr u16 kMaxQscale = 63u;
inline constexpr u16 kSupportedVersion = 2u;
inline constexpr u32 kWordBits = 16u;
inline constexpr u32 kByteBits = 8u;
inline constexpr u32 kMaxAcVlcBits = 16u;
inline constexpr u32 kEscapePrefixBits = 6u;
inline constexpr u32 kDcBits = 10u;
inline constexpr u32 kSignBit10 = 0x200u;
inline constexpr u32 kMask10 = 0x3FFu;
inline constexpr i32 kIdctVerticalShift = 3;
inline constexpr i32 kIdctHorizontalShift = 4;
inline constexpr i32 kIdctProductShift = 7;
inline constexpr i32 kIdctVerticalOutShift = 4;
inline constexpr i32 kIdctVerticalBits = 13;
inline constexpr i32 kIdctHorizontalBits = 17;
inline constexpr i32 kIdctBias = 128;
inline constexpr i32 kIdctOutShift = 8;
inline constexpr i32 kSignedByteMin = -128;
inline constexpr i32 kSignedByteMax = 127;
inline constexpr i32 kDcNullQscaleFactor = 4;
inline constexpr i32 kNegRoundOffset = 7;
inline constexpr i32 kPosRoundOffset = 4;
inline constexpr i32 kQuantShift = 3;
inline constexpr i32 kMaxDequant = 2047;
inline constexpr i32 kYcbcrLumaScale = 256;
inline constexpr i32 kYcbcrCrToR = 359;
inline constexpr i32 kYcbcrCbToG = -88;
inline constexpr i32 kYcbcrCrToG = -183;
inline constexpr i32 kYcbcrGreenAlignMask = ~31;
inline constexpr i32 kYcbcrCbToB = 454;
inline constexpr i32 kMaxChannel = 255;
inline constexpr std::byte kOpaqueAlpha{255};

inline constexpr std::array<u8, kBlockSize> kZigZag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

inline constexpr std::array<u8, kBlockSize> kQuantTable = {
    2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
    34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
    35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
};

// Q15 cosine basis, floor(32768 * cos((2x+1)u*pi/16)), with DC scaled by 1/sqrt(2).
inline constexpr std::array<i16, kBlockSize> kBasis = {
    23170,  23170,  23170,  23170, 23170, 23170,  23170,  23170,  32138,  27245,  18204,  6392,   -6393,
    -18205, -27246, -32139, 30273, 12539, -12540, -30274, -30274, -12540, 12539,  30273,  27245,  -6393,
    -32139, -18205, 18204,  32138, 6392,  -27246, 23170,  -23171, -23171, 23170,  23170,  -23171, -23171,
    23170,  18204,  -32139, 6392,  27245, -27246, -6393,  32138,  -18205, 12539,  -30274, 30273,  -12540,
    -12540, 30273,  -30274, 12539, 6392,  -18205, 27245,  -32139, 32138,  -27246, 18204,  -6393};

struct AcVlc {
    u16 code;
    u8 bits;
    u8 run;
    i8 level;
};

// Standard MPEG-1/PS1 MDEC AC VLC table (non-DC coefficients).
inline constexpr std::array<AcVlc, 111> kAcTable = {{
    {0x03, 2, 0, 1},   {0x03, 3, 1, 1},   {0x04, 4, 0, 2},   {0x05, 4, 2, 1},   {0x05, 5, 0, 3},   {0x06, 5, 4, 1},
    {0x07, 5, 3, 1},   {0x04, 6, 7, 1},   {0x05, 6, 6, 1},   {0x06, 6, 1, 2},   {0x07, 6, 5, 1},   {0x04, 7, 2, 2},
    {0x05, 7, 9, 1},   {0x06, 7, 0, 4},   {0x07, 7, 8, 1},   {0x20, 8, 13, 1},  {0x21, 8, 0, 6},   {0x22, 8, 12, 1},
    {0x23, 8, 11, 1},  {0x24, 8, 3, 2},   {0x25, 8, 1, 3},   {0x26, 8, 0, 5},   {0x27, 8, 10, 1},  {0x08, 10, 16, 1},
    {0x09, 10, 5, 2},  {0x0A, 10, 0, 7},  {0x0B, 10, 2, 3},  {0x0C, 10, 1, 4},  {0x0D, 10, 15, 1}, {0x0E, 10, 14, 1},
    {0x0F, 10, 4, 2},  {0x10, 12, 0, 11}, {0x11, 12, 8, 2},  {0x12, 12, 4, 3},  {0x13, 12, 0, 10}, {0x14, 12, 2, 4},
    {0x15, 12, 7, 2},  {0x16, 12, 21, 1}, {0x17, 12, 20, 1}, {0x18, 12, 0, 9},  {0x19, 12, 19, 1}, {0x1A, 12, 18, 1},
    {0x1B, 12, 1, 5},  {0x1C, 12, 3, 3},  {0x1D, 12, 0, 8},  {0x1E, 12, 6, 2},  {0x1F, 12, 17, 1}, {0x10, 13, 10, 2},
    {0x11, 13, 9, 2},  {0x12, 13, 5, 3},  {0x13, 13, 3, 4},  {0x14, 13, 2, 5},  {0x15, 13, 1, 7},  {0x16, 13, 1, 6},
    {0x17, 13, 0, 15}, {0x18, 13, 0, 14}, {0x19, 13, 0, 13}, {0x1A, 13, 0, 12}, {0x1B, 13, 26, 1}, {0x1C, 13, 25, 1},
    {0x1D, 13, 24, 1}, {0x1E, 13, 23, 1}, {0x1F, 13, 22, 1}, {0x10, 14, 0, 31}, {0x11, 14, 0, 30}, {0x12, 14, 0, 29},
    {0x13, 14, 0, 28}, {0x14, 14, 0, 27}, {0x15, 14, 0, 26}, {0x16, 14, 0, 25}, {0x17, 14, 0, 24}, {0x18, 14, 0, 23},
    {0x19, 14, 0, 22}, {0x1A, 14, 0, 21}, {0x1B, 14, 0, 20}, {0x1C, 14, 0, 19}, {0x1D, 14, 0, 18}, {0x1E, 14, 0, 17},
    {0x1F, 14, 0, 16}, {0x10, 15, 0, 40}, {0x11, 15, 0, 39}, {0x12, 15, 0, 38}, {0x13, 15, 0, 37}, {0x14, 15, 0, 36},
    {0x15, 15, 0, 35}, {0x16, 15, 0, 34}, {0x17, 15, 0, 33}, {0x18, 15, 0, 32}, {0x19, 15, 1, 14}, {0x1A, 15, 1, 13},
    {0x1B, 15, 1, 12}, {0x1C, 15, 1, 11}, {0x1D, 15, 1, 10}, {0x1E, 15, 1, 9},  {0x1F, 15, 1, 8},  {0x10, 16, 1, 18},
    {0x11, 16, 1, 17}, {0x12, 16, 1, 16}, {0x13, 16, 1, 15}, {0x14, 16, 6, 3},  {0x15, 16, 16, 2}, {0x16, 16, 15, 2},
    {0x17, 16, 14, 2}, {0x18, 16, 13, 2}, {0x19, 16, 12, 2}, {0x1A, 16, 11, 2}, {0x1B, 16, 31, 1}, {0x1C, 16, 30, 1},
    {0x1D, 16, 29, 1}, {0x1E, 16, 28, 1}, {0x1F, 16, 27, 1},
}};

} // namespace bof3::importer::mdec_detail
