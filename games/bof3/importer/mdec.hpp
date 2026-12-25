#pragma once

#include <bof3/types.hpp>

#include "mdec_tables.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

namespace bof3::importer {

// Stateless PS1 STR/MDEC v2 bitstream + 8x8 integer IDCT + YCbCr->RGB decoder.
// Standard PS1 MDEC specification (https://psx-spx.consoledev.net/macroblockdecodermdec/).
class MdecDecoder {
public:
    static std::expected<void, std::string_view> DecodeRgb24(std::span<const std::byte> bytes, u16 width, u16 height,
                                                             std::span<std::byte> output) noexcept {
        return DecodeImpl<mdec_detail::kRgbChannels>(bytes, width, height, output);
    }

    static std::expected<void, std::string_view> DecodeRgba8(std::span<const std::byte> bytes, u16 width, u16 height,
                                                             std::span<std::byte> output) noexcept {
        return DecodeImpl<mdec_detail::kRgbaChannels>(bytes, width, height, output);
    }

private:
    using AcVlc = mdec_detail::AcVlc;

    // A short code must never consume the prefix of a longer code. Include the
    // reserved end-of-block and escape prefixes in this invariant.
    static_assert([] {
        for (const auto& entry : mdec_detail::kAcTable) {
            if (entry.bits < 2 || entry.bits > mdec_detail::kMaxAcVlcBits || entry.code >= (1 << entry.bits))
                return false;
            if ((entry.code >> (entry.bits - 2)) == 2) return false;
            if (entry.bits < mdec_detail::kEscapePrefixBits
                    ? entry.code == 0
                    : (entry.code >> (entry.bits - mdec_detail::kEscapePrefixBits)) == 1)
                return false;
            for (const auto& other : mdec_detail::kAcTable) {
                if (&entry != &other && other.bits >= entry.bits &&
                    (other.code >> (other.bits - entry.bits)) == entry.code)
                    return false;
            }
        }
        return true;
    }());

    class BitReader {
    public:
        explicit BitReader(std::span<const std::byte> data) noexcept : m_data(data) {}

        std::optional<u32> Peek(u32 n) noexcept {
            while (m_bits_left < n && m_word_idx * 2u + 1u < m_data.size()) {
                const u32 w = Rd16(m_data, m_word_idx * 2u);
                ++m_word_idx;
                m_buf = (m_buf << mdec_detail::kWordBits) | w;
                m_bits_left += mdec_detail::kWordBits;
            }
            if (m_bits_left < n) return std::nullopt;
            return static_cast<u32>((m_buf >> (m_bits_left - n)) & ((u64{1} << n) - 1u));
        }

        std::optional<u32> Read(u32 n) noexcept {
            const auto value = Peek(n);
            if (!value) return std::nullopt;
            m_bits_left -= n;
            return value;
        }

    private:
        std::span<const std::byte> m_data;
        usize m_word_idx = 0;
        u64 m_buf = 0;
        u32 m_bits_left = 0;
    };

    static u16 Rd16(std::span<const std::byte> data, usize off) noexcept {
        return static_cast<u16>(std::to_integer<u8>(data[off]) |
                                (static_cast<u16>(std::to_integer<u8>(data[off + 1u])) << mdec_detail::kByteBits));
    }

    static i32 SignExtend10(u32 v) noexcept {
        return (v & mdec_detail::kSignBit10) != 0u ? static_cast<i32>(v | ~mdec_detail::kMask10)
                                                   : static_cast<i32>(v & mdec_detail::kMask10);
    }

    static i32 WrapSigned(i32 value, i32 bits) noexcept {
        const auto sign = 1 << (bits - 1);
        return ((value + sign) & (2 * sign - 1)) - sign;
    }

    // Each pass transposes the result. Hardware truncates every product before summing,
    // with different precision on the two axes. A float IDCT loses the dark fade levels.
    using Block = std::array<i16, mdec_detail::kBlockSize>;
    static Block transform(const Block& input, bool vertical) noexcept {
        using namespace mdec_detail;
        Block result{};
        for (usize column = 0; column < kBlockDim; ++column) {
            std::array<i32, kBlockDim> sums{};
            for (usize frequency = 0; frequency < kBlockDim; ++frequency) {
                const i32 value = input[frequency * kBlockDim + column];
                if (!value) continue;
                for (usize x = 0; x < kBlockDim; ++x) {
                    const i32 scale =
                        kBasis[frequency * kBlockDim + x] >> (vertical ? kIdctVerticalShift : kIdctHorizontalShift);
                    sums[x] += (value * scale) >> kIdctProductShift;
                }
            }
            for (usize x = 0; x < kBlockDim; ++x) {
                result[column * kBlockDim + x] = static_cast<i16>(
                    vertical ? WrapSigned(sums[x] >> kIdctVerticalOutShift, kIdctVerticalBits)
                             : std::clamp((WrapSigned(sums[x], kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift,
                                          kSignedByteMin, kSignedByteMax));
            }
        }
        return result;
    }

    static i16 Coefficient(i32 level, usize pos, u16 qscale) noexcept {
        using namespace mdec_detail;
        if (!qscale) return static_cast<i16>(level * kDcNullQscaleFactor);
        i32 magnitude = std::abs(level) * kQuantTable[pos];
        if (pos) magnitude = (magnitude * qscale + (level < 0 ? kNegRoundOffset : kPosRoundOffset)) >> kQuantShift;
        const i32 odd = std::clamp(magnitude * 2 - 1, 0, kMaxDequant);
        return static_cast<i16>(level < 0 ? -odd : odd);
    }

    static std::expected<AcVlc, std::string_view> ReadAc(BitReader& bits) noexcept {
        for (const auto& entry : mdec_detail::kAcTable) {
            const auto code = bits.Peek(entry.bits);
            if (!code) return std::unexpected("truncated MDEC code");
            if (*code != entry.code) continue;
            (void)bits.Read(entry.bits);
            return entry;
        }
        return std::unexpected("invalid MDEC coefficient code");
    }

    static std::expected<void, std::string_view> DecodeBlock(BitReader& bits, u16 qscale, Block& output) noexcept {
        using namespace mdec_detail;
        Block coeff{};
        const auto dc = bits.Read(kDcBits);
        if (!dc) return std::unexpected("truncated MDEC code");
        coeff[0] = Coefficient(SignExtend10(*dc), 0, qscale);
        usize idx = 0;
        // The compressed v2 stream has a mandatory two-bit terminator. Padding words
        // belong to the expanded run-level stream and cannot be skipped here.
        for (;;) {
            const auto next2 = bits.Peek(2);
            if (!next2) return std::unexpected("truncated MDEC code");
            if (*next2 == 2) break;
            u32 run = 0;
            i32 level = 0;
            const auto next6 = bits.Peek(kEscapePrefixBits);
            if (!next6) return std::unexpected("truncated MDEC code");
            if (*next6 == 1) {
                (void)bits.Read(kEscapePrefixBits);
                const auto esc_run = bits.Read(kEscapePrefixBits);
                const auto esc_level = bits.Read(kDcBits);
                if (!esc_run || !esc_level) return std::unexpected("truncated MDEC code");
                run = *esc_run;
                level = SignExtend10(*esc_level);
            } else {
                const auto code = ReadAc(bits);
                if (!code) return std::unexpected(code.error());
                const auto sign = bits.Read(1);
                if (!sign) return std::unexpected("truncated MDEC code");
                run = code->run;
                level = *sign ? -code->level : code->level;
            }
            idx += run + 1;
            if (idx >= coeff.size()) return std::unexpected("MDEC coefficient outside block");
            const usize pos = qscale ? kZigZag[idx] : idx;
            coeff[pos] = Coefficient(level, pos, qscale);
        }
        (void)bits.Read(2);
        output = transform(transform(coeff, true), false);
        return {};
    }

    static std::byte Channel(i32 luma, i32 chroma) noexcept {
        using namespace mdec_detail;
        const auto value =
            (WrapSigned(luma * kYcbcrLumaScale + chroma, kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift;
        return static_cast<std::byte>(std::clamp(value + kIdctBias, 0, kMaxChannel));
    }

    template <usize kChannels>
    static void WriteMacroblock(std::span<std::byte> output, u16 width, u16 height, u32 bx, u32 by, const Block& cr,
                                const Block& cb,
                                const std::array<Block, mdec_detail::kLumaBlocksPerMb>& y_blk) noexcept {
        using namespace mdec_detail;
        static_assert(kChannels == kRgbChannels || kChannels == kRgbaChannels);
        for (u32 ly = 0; ly < static_cast<u32>(kMacroblockDim); ++ly) {
            const u32 py = by + ly;
            if (py >= height) continue;
            for (u32 lx = 0; lx < static_cast<u32>(kMacroblockDim); ++lx) {
                const u32 px = bx + lx;
                if (px >= width) continue;
                const usize sub = (ly >= kBlockDim ? 2u : 0u) + (lx >= kBlockDim ? 1u : 0u);
                const i32 luma = y_blk[sub][(ly & kBlockIndexMask) * kBlockDim + (lx & kBlockIndexMask)];
                const i32 blue = cb[(ly >> 1u) * kBlockDim + (lx >> 1u)];
                const i32 red = cr[(ly >> 1u) * kBlockDim + (lx >> 1u)];
                const usize dst = (usize{py} * width + px) * kChannels;
                output[dst] = Channel(luma, kYcbcrCrToR * red);
                output[dst + 1u] = Channel(luma, kYcbcrCbToG * blue + ((kYcbcrCrToG * red) & kYcbcrGreenAlignMask));
                output[dst + 2u] = Channel(luma, kYcbcrCbToB * blue);
                if constexpr (kChannels == kRgbaChannels) output[dst + kRgbChannels] = kOpaqueAlpha;
            }
        }
    }

    template <usize kChannels>
    static std::expected<void, std::string_view> DecodeImpl(std::span<const std::byte> bytes, u16 width, u16 height,
                                                            std::span<std::byte> output) noexcept {
        using namespace mdec_detail;
        if (width == 0u || height == 0u) return std::unexpected("invalid MDEC dimensions");
        if (output.size() != usize{width} * height * kChannels)
            return std::unexpected("MDEC output buffer size mismatch");
        if (bytes.size() < kHeaderBytes) return std::unexpected("truncated MDEC frame");
        const u16 qscale = Rd16(bytes, kQscaleOffset);
        const u16 version = Rd16(bytes, kVersionOffset);
        if (qscale > kMaxQscale) return std::unexpected("invalid MDEC quantizer");
        if (version != kSupportedVersion) return std::unexpected("unsupported MDEC bitstream version");

        BitReader bits(bytes.subspan(kHeaderBytes));
        const u32 mb_w = (u32{width} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);
        const u32 mb_h = (u32{height} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);

        Block cr{};
        Block cb{};
        std::array<Block, kLumaBlocksPerMb> y_blk{};

        // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
        for (u32 mx = 0; mx < mb_w; ++mx) {
            for (u32 my = 0; my < mb_h; ++my) {
                if (const auto res = DecodeBlock(bits, qscale, cr); !res) return res;
                if (const auto res = DecodeBlock(bits, qscale, cb); !res) return res;
                for (auto& block : y_blk) {
                    if (const auto res = DecodeBlock(bits, qscale, block); !res) return res;
                }
                WriteMacroblock<kChannels>(output, width, height, mx * static_cast<u32>(kMacroblockDim),
                                           my * static_cast<u32>(kMacroblockDim), cr, cb, y_blk);
            }
        }
        return {};
    }
};

} // namespace bof3::importer
