#include <bof3/assets/codecs/mdec.hpp>
#include <engine/core/bytes.hpp>

#include "mdec_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::assets::codecs::mdec {
namespace {

using core::byte;
using core::ByteSpan;
using core::i16;
using core::i32;
using core::MutByteSpan;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using detail::BitReader;
using detail::Block;
using detail::DecodeBlock;
using detail::kBlockDim;
using detail::kBlockSize;
using detail::kIdctBias;
using detail::kIdctOutShift;
using detail::kQuantTable;
using detail::kZigZag;

constexpr usize kMacroblockDim = 16u;
constexpr usize kMacroblockMask = kMacroblockDim - 1u;
constexpr usize kBlockIndexMask = kBlockDim - 1u;
constexpr usize kLumaBlocksPerMb = 4u;
constexpr usize kQscaleOffset = 4u;
constexpr usize kVersionOffset = 6u;
constexpr u16 kMaxQscale = 63u;
constexpr u16 kVersion2 = 2u;
constexpr u16 kVersion3 = 3u;
constexpr i32 kYcbcrCrToR = 359;
constexpr i32 kYcbcrCbToG = -88;
constexpr i32 kYcbcrCrToG = -183;
constexpr i32 kYcbcrGreenAlignMask = ~31;
constexpr i32 kYcbcrCbToB = 454;
constexpr i32 kMaxChannel = 255;
constexpr i32 kWrapModMask = 511;
constexpr usize kWrapClampLutSize = 513u; // [0..511] + carry (0 or 1).
constexpr u32 kOpaqueAlphaU32 = 0xFF000000u;
constexpr i32 kYcbcrHalfOffset = 256;
constexpr i32 kYcbcrRoundBitShift = 7;
constexpr u32 kGreenChannelShift = 8u;
constexpr u32 kBlueChannelShift = 16u;
constexpr usize kChromaOffsetTr = 4u;
constexpr usize kChromaOffsetBl = 32u;
constexpr usize kChromaOffsetBr = 36u;
constexpr usize kLumaBrIndex = 3u;
constexpr u8 kLumaDcMaskBit0 = 4u;
constexpr u8 kLumaDcMaskBit1 = 8u;
constexpr u8 kLumaDcMaskBit2 = 16u;
constexpr u8 kLumaDcMaskBit3 = 32u;

// Branchless clamp for ((WrapSigned(luma*256 + chroma, 17) + 128) >> 8) + 128.
// Index is ((luma + (chroma >> 8)) & 511) + ((chroma >> 7) & 1), spanning [0, 512].
consteval std::array<u8, kWrapClampLutSize> BuildWrapClampLut() {
    std::array<u8, kWrapClampLutSize> lut{};
    for (usize i = 0u; i < lut.size(); ++i) {
        lut[i] = static_cast<u8>(std::clamp(static_cast<i32>(i) - kIdctBias, 0, kMaxChannel));
    }
    return lut;
}

constexpr auto kWrapClampLut = BuildWrapClampLut();

template <usize kChannels> void StoreRgb(byte* dst, u8 r, u8 g, u8 b) noexcept {
    if constexpr (kChannels == kRgbaChannels) {
        const u32 px = u32{r} | (u32{g} << 8u) | (u32{b} << 16u) | kOpaqueAlphaU32;
        std::memcpy(dst, &px, sizeof(px));
    } else {
        dst[0] = static_cast<byte>(r);
        dst[1] = static_cast<byte>(g);
        dst[2] = static_cast<byte>(b);
    }
}

struct ChromaParams {
    i32 r_hi = 0;
    i32 g_hi = 0;
    i32 b_hi = 0;
    const u8* r_lut = kWrapClampLut.data();
    const u8* g_lut = kWrapClampLut.data();
    const u8* b_lut = kWrapClampLut.data();
};

[[nodiscard]] ChromaParams MakeChromaParams(i32 red, i32 blue) noexcept {
    const i32 chroma_r = kYcbcrCrToR * red;
    const i32 chroma_g = kYcbcrCbToG * blue + ((kYcbcrCrToG * red) & kYcbcrGreenAlignMask);
    const i32 chroma_b = kYcbcrCbToB * blue;
    return ChromaParams{
        (chroma_r >> kIdctOutShift) + kYcbcrHalfOffset,
        (chroma_g >> kIdctOutShift) + kYcbcrHalfOffset,
        (chroma_b >> kIdctOutShift) + kYcbcrHalfOffset,
        kWrapClampLut.data() + ((chroma_r >> kYcbcrRoundBitShift) & 1),
        kWrapClampLut.data() + ((chroma_g >> kYcbcrRoundBitShift) & 1),
        kWrapClampLut.data() + ((chroma_b >> kYcbcrRoundBitShift) & 1),
    };
}

[[nodiscard]] u32 PackRgbaLut(i32 luma, const ChromaParams& c) noexcept {
    const u32 r = c.r_lut[(luma + c.r_hi) & kWrapModMask];
    const u32 g = c.g_lut[(luma + c.g_hi) & kWrapModMask];
    const u32 b = c.b_lut[(luma + c.b_hi) & kWrapModMask];
    return r | (g << kGreenChannelShift) | (b << kBlueChannelShift) | kOpaqueAlphaU32;
}

template <usize kChannels> void WritePixelLut(byte* dst, i32 luma, const ChromaParams& c) noexcept {
    StoreRgb<kChannels>(dst, c.r_lut[(luma + c.r_hi) & kWrapModMask], c.g_lut[(luma + c.g_hi) & kWrapModMask],
                        c.b_lut[(luma + c.b_hi) & kWrapModMask]);
}

template <usize kChannels> void WriteSubblockSolid(byte* base, usize row_stride, i32 luma, i32 red, i32 blue) noexcept {
    const ChromaParams c = MakeChromaParams(red, blue);
    const u8 r = c.r_lut[(luma + c.r_hi) & kWrapModMask];
    const u8 g = c.g_lut[(luma + c.g_hi) & kWrapModMask];
    const u8 b = c.b_lut[(luma + c.b_hi) & kWrapModMask];
    if constexpr (kChannels == kRgbaChannels) {
        const u32 px = u32{r} | (u32{g} << 8u) | (u32{b} << 16u) | kOpaqueAlphaU32;
        const std::array<u32, kBlockDim> row_px = {px, px, px, px, px, px, px, px};
        for (usize y = 0u; y < kBlockDim; ++y) {
            std::memcpy(base + y * row_stride, row_px.data(), sizeof(row_px));
        }
    } else {
        for (usize y = 0u; y < kBlockDim; ++y) {
            byte* row = base + y * row_stride;
            for (usize x = 0u; x < kBlockDim; ++x) {
                StoreRgb<kChannels>(row + x * kChannels, r, g, b);
            }
        }
    }
}

template <usize kChannels>
void WriteSubblockFlatLuma(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc, bool cb_dc,
                           i16 cr_val, i16 cb_val, usize chroma_offset, i16 y_val) noexcept {
    for (usize qy = 0u; qy < kBlockDim / 2u; ++qy) {
        byte* row0 = base + qy * 2u * row_stride;
        byte* row1 = row0 + row_stride;
        const usize c_row = chroma_offset + qy * kBlockDim;
        for (usize qx = 0u; qx < kBlockDim / 2u; ++qx) {
            const ChromaParams c = MakeChromaParams(cr_dc ? cr_val : cr[c_row + qx], cb_dc ? cb_val : cb[c_row + qx]);
            if constexpr (kChannels == kRgbaChannels) {
                const u32 px = PackRgbaLut(y_val, c);
                const u64 pair = u64{px} | (u64{px} << 32u);
                std::memcpy(row0, &pair, sizeof(pair));
                std::memcpy(row1, &pair, sizeof(pair));
            } else {
                const u8 r = c.r_lut[(y_val + c.r_hi) & kWrapModMask];
                const u8 g = c.g_lut[(y_val + c.g_hi) & kWrapModMask];
                const u8 b = c.b_lut[(y_val + c.b_hi) & kWrapModMask];
                StoreRgb<kChannels>(row0, r, g, b);
                StoreRgb<kChannels>(row0 + kChannels, r, g, b);
                StoreRgb<kChannels>(row1, r, g, b);
                StoreRgb<kChannels>(row1 + kChannels, r, g, b);
            }
            row0 += kChannels * 2u;
            row1 += kChannels * 2u;
        }
    }
}

template <usize kChannels>
void WriteSubblock(byte* base, usize row_stride, const Block& cr, const Block& cb, bool cr_dc, bool cb_dc, i16 cr_val,
                   i16 cb_val, usize chroma_offset, const Block& y_blk, bool y_dc, i16 y_val) noexcept {
    if (cr_dc && cb_dc && y_dc) {
        WriteSubblockSolid<kChannels>(base, row_stride, y_val, cr_val, cb_val);
        return;
    }
    if (y_dc) {
        WriteSubblockFlatLuma<kChannels>(base, row_stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset, y_val);
        return;
    }
    if constexpr (kChannels == kRgbaChannels) {
        detail::ConvertYcbcrSubblockRgba8Simd(base, row_stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset,
                                              y_blk);
    } else {
        detail::ConvertYcbcrSubblockRgb24Simd(base, row_stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset,
                                              y_blk);
    }
}

struct MacroblockState {
    Block cr{};
    Block cb{};
    std::array<Block, kLumaBlocksPerMb> y_blk{};
    std::array<i16, kLumaBlocksPerMb> y_dc{};
    i16 cr_dc = 0;
    i16 cb_dc = 0;
    u8 dc_mask = 0u;
};

template <usize kChannels>
void WriteMacroblock(MutByteSpan output, u16 width, u16 height, u32 bx, u32 by, MacroblockState& mb) noexcept {
    static_assert(kChannels == kRgbChannels || kChannels == kRgbaChannels);
    const usize row_stride = usize{width} * kChannels;
    const bool cr_is_dc = (mb.dc_mask & 1u) != 0u;
    const bool cb_is_dc = (mb.dc_mask & 2u) != 0u;
    if (bx + kMacroblockDim <= width && by + kMacroblockDim <= height) {
        byte* mb_base = output.data() + usize{by} * row_stride + usize{bx} * kChannels;
        WriteSubblock<kChannels>(mb_base, row_stride, mb.cr, mb.cb, cr_is_dc, cb_is_dc, mb.cr_dc, mb.cb_dc, 0u,
                                 mb.y_blk[0], (mb.dc_mask & kLumaDcMaskBit0) != 0u, mb.y_dc[0]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * kChannels, row_stride, mb.cr, mb.cb, cr_is_dc, cb_is_dc,
                                 mb.cr_dc, mb.cb_dc, kChromaOffsetTr, mb.y_blk[1], (mb.dc_mask & kLumaDcMaskBit1) != 0u,
                                 mb.y_dc[1]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * row_stride, row_stride, mb.cr, mb.cb, cr_is_dc, cb_is_dc,
                                 mb.cr_dc, mb.cb_dc, kChromaOffsetBl, mb.y_blk[2], (mb.dc_mask & kLumaDcMaskBit2) != 0u,
                                 mb.y_dc[2]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * row_stride + kBlockDim * kChannels, row_stride, mb.cr, mb.cb,
                                 cr_is_dc, cb_is_dc, mb.cr_dc, mb.cb_dc, kChromaOffsetBr, mb.y_blk[kLumaBrIndex],
                                 (mb.dc_mask & kLumaDcMaskBit3) != 0u, mb.y_dc[kLumaBrIndex]);
        return;
    }
    if (cr_is_dc) mb.cr.fill(mb.cr_dc);
    if (cb_is_dc) mb.cb.fill(mb.cb_dc);
    for (usize i = 0u; i < kLumaBlocksPerMb; ++i) {
        if ((mb.dc_mask & static_cast<u8>(kLumaDcMaskBit0 << i)) != 0u) mb.y_blk[i].fill(mb.y_dc[i]);
    }
    for (u32 ly = 0u; ly < static_cast<u32>(kMacroblockDim); ++ly) {
        const u32 py = by + ly;
        if (py >= height) continue;
        byte* row = output.data() + usize{py} * row_stride + usize{bx} * kChannels;
        for (u32 lx = 0u; lx < static_cast<u32>(kMacroblockDim); ++lx) {
            if (bx + lx >= width) break;
            const usize sub = (ly >= kBlockDim ? 2u : 0u) + (lx >= kBlockDim ? 1u : 0u);
            const i32 luma = mb.y_blk[sub][(ly & kBlockIndexMask) * kBlockDim + (lx & kBlockIndexMask)];
            const ChromaParams c = MakeChromaParams(mb.cr[(ly >> 1u) * kBlockDim + (lx >> 1u)],
                                                    mb.cb[(ly >> 1u) * kBlockDim + (lx >> 1u)]);
            WritePixelLut<kChannels>(row + usize{lx} * kChannels, luma, c);
        }
    }
}

template <usize kChannels, bool kQScaleZero, bool kVersion3>
std::expected<void, std::string_view> DecodeLoop(BitReader& bits, u16 qscale, u16 width, u16 height,
                                                 MutByteSpan output) noexcept {
    std::array<i32, kBlockSize> scaled_quant_zz{};
    if constexpr (!kQScaleZero) {
        const i32 qs = i32{qscale};
        for (usize idx = 0u; idx < kBlockSize; ++idx) {
            scaled_quant_zz[idx] = i32{kQuantTable[kZigZag[idx]]} * qs;
        }
    }

    const u32 mb_w = (u32{width} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);
    const u32 mb_h = (u32{height} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);

    MacroblockState mb{};
    i32 dc_cr = 0;
    i32 dc_cb = 0;
    i32 dc_y = 0;

    // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
    for (u32 mx = 0u; mx < mb_w; ++mx) {
        for (u32 my = 0u; my < mb_h; ++my) {
            mb.dc_mask = 0u;
            const auto cr_dc =
                DecodeBlock<kQScaleZero, kVersion3>(bits, scaled_quant_zz.data(), false, dc_cr, mb.cr_dc, mb.cr);
            if (!cr_dc) return std::unexpected(cr_dc.error());
            if (*cr_dc) mb.dc_mask |= 1u;
            const auto cb_dc =
                DecodeBlock<kQScaleZero, kVersion3>(bits, scaled_quant_zz.data(), false, dc_cb, mb.cb_dc, mb.cb);
            if (!cb_dc) return std::unexpected(cb_dc.error());
            if (*cb_dc) mb.dc_mask |= 2u;
            for (usize i = 0u; i < kLumaBlocksPerMb; ++i) {
                const auto y_dc = DecodeBlock<kQScaleZero, kVersion3>(bits, scaled_quant_zz.data(), true, dc_y,
                                                                      mb.y_dc[i], mb.y_blk[i]);
                if (!y_dc) return std::unexpected(y_dc.error());
                if (*y_dc) mb.dc_mask |= static_cast<u8>(kLumaDcMaskBit0 << i);
            }
            WriteMacroblock<kChannels>(output, width, height, mx * static_cast<u32>(kMacroblockDim),
                                       my * static_cast<u32>(kMacroblockDim), mb);
        }
    }
    return {};
}

template <usize kChannels, bool kQScaleZero>
std::expected<void, std::string_view> DecodeImpl(BitReader& bits, u16 qscale, u16 version, u16 width, u16 height,
                                                 MutByteSpan output) noexcept {
    if (version == kVersion3) {
        return DecodeLoop<kChannels, kQScaleZero, true>(bits, qscale, width, height, output);
    }
    return DecodeLoop<kChannels, kQScaleZero, false>(bits, qscale, width, height, output);
}

template <usize kChannels>
std::expected<void, std::string_view> DecodeEntry(ByteSpan bytes, u16 width, u16 height, MutByteSpan output) noexcept {
    if (width == 0u || height == 0u) return std::unexpected("invalid MDEC dimensions");
    if (output.size() != usize{width} * height * kChannels) return std::unexpected("MDEC output buffer size mismatch");
    if (bytes.size() < kHeaderBytes) return std::unexpected("truncated MDEC frame");
    const u16 qscale = core::LoadLe<u16>(bytes.data() + kQscaleOffset);
    const u16 version = core::LoadLe<u16>(bytes.data() + kVersionOffset);
    if (qscale > kMaxQscale) return std::unexpected("invalid MDEC quantizer");
    if (version != kVersion2 && version != kVersion3) return std::unexpected("unsupported MDEC bitstream version");

    BitReader bits(bytes.subspan(kHeaderBytes));
    if (qscale == 0u) {
        return DecodeImpl<kChannels, true>(bits, qscale, version, width, height, output);
    }
    return DecodeImpl<kChannels, false>(bits, qscale, version, width, height, output);
}

} // namespace

std::expected<void, std::string_view> DecodeFrame(ByteSpan bitstream, u16 width, u16 height,
                                                  MutByteSpan out_rgba) noexcept {
    return DecodeEntry<kRgbaChannels>(bitstream, width, height, out_rgba);
}

std::expected<void, std::string_view> DecodeFrameRgb24(ByteSpan bitstream, u16 width, u16 height,
                                                       MutByteSpan out_rgb) noexcept {
    return DecodeEntry<kRgbChannels>(bitstream, width, height, out_rgb);
}

} // namespace bof3::assets::codecs::mdec
