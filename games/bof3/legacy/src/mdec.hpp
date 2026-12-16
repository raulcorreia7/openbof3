#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

namespace bof3::legacy {

// Stateless PS1 STR/MDEC v2 bitstream + 8x8 integer IDCT + YCbCr->RGB decoder.
// Standard PS1 MDEC specification (https://psx-spx.consoledev.net/macroblockdecodermdec/).
class MdecDecoder {
public:
    static std::expected<void, std::string_view> decode_rgb24(std::span<const std::byte> bytes, std::uint16_t width,
                                                              std::uint16_t height,
                                                              std::span<std::byte> output) noexcept {
        return decode_impl<3u>(bytes, width, height, output);
    }

    static std::expected<void, std::string_view> decode_rgba8(std::span<const std::byte> bytes, std::uint16_t width,
                                                              std::uint16_t height,
                                                              std::span<std::byte> output) noexcept {
        return decode_impl<4u>(bytes, width, height, output);
    }

private:
    static constexpr std::array<std::uint8_t, 64> kZigZag = {
        0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
        41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
        30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    };

    static constexpr std::array<std::uint8_t, 64> kQuantTable = {
        2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
        34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
        35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
    };

    struct AcVlc {
        std::uint16_t code;
        std::uint8_t bits;
        std::uint8_t run;
        std::int8_t level;
    };

    // Standard MPEG-1/PS1 MDEC AC VLC table (non-DC coefficients).
    static constexpr std::array<AcVlc, 111> kAcTable = {{
        {0x03, 2, 0, 1},   {0x03, 3, 1, 1},   {0x04, 4, 0, 2},   {0x05, 4, 2, 1},   {0x05, 5, 0, 3},
        {0x06, 5, 4, 1},   {0x07, 5, 3, 1},   {0x04, 6, 7, 1},   {0x05, 6, 6, 1},   {0x06, 6, 1, 2},
        {0x07, 6, 5, 1},   {0x04, 7, 2, 2},   {0x05, 7, 9, 1},   {0x06, 7, 0, 4},   {0x07, 7, 8, 1},
        {0x20, 8, 13, 1},  {0x21, 8, 0, 6},   {0x22, 8, 12, 1},  {0x23, 8, 11, 1},  {0x24, 8, 3, 2},
        {0x25, 8, 1, 3},   {0x26, 8, 0, 5},   {0x27, 8, 10, 1},  {0x08, 10, 16, 1}, {0x09, 10, 5, 2},
        {0x0A, 10, 0, 7},  {0x0B, 10, 2, 3},  {0x0C, 10, 1, 4},  {0x0D, 10, 15, 1}, {0x0E, 10, 14, 1},
        {0x0F, 10, 4, 2},  {0x10, 12, 0, 11}, {0x11, 12, 8, 2},  {0x12, 12, 4, 3},  {0x13, 12, 0, 10},
        {0x14, 12, 2, 4},  {0x15, 12, 7, 2},  {0x16, 12, 21, 1}, {0x17, 12, 20, 1}, {0x18, 12, 0, 9},
        {0x19, 12, 19, 1}, {0x1A, 12, 18, 1}, {0x1B, 12, 1, 5},  {0x1C, 12, 3, 3},  {0x1D, 12, 0, 8},
        {0x1E, 12, 6, 2},  {0x1F, 12, 17, 1}, {0x10, 13, 10, 2}, {0x11, 13, 9, 2},  {0x12, 13, 5, 3},
        {0x13, 13, 3, 4},  {0x14, 13, 2, 5},  {0x15, 13, 1, 7},  {0x16, 13, 1, 6},  {0x17, 13, 0, 15},
        {0x18, 13, 0, 14}, {0x19, 13, 0, 13}, {0x1A, 13, 0, 12}, {0x1B, 13, 26, 1}, {0x1C, 13, 25, 1},
        {0x1D, 13, 24, 1}, {0x1E, 13, 23, 1}, {0x1F, 13, 22, 1}, {0x10, 14, 0, 31}, {0x11, 14, 0, 30},
        {0x12, 14, 0, 29}, {0x13, 14, 0, 28}, {0x14, 14, 0, 27}, {0x15, 14, 0, 26}, {0x16, 14, 0, 25},
        {0x17, 14, 0, 24}, {0x18, 14, 0, 23}, {0x19, 14, 0, 22}, {0x1A, 14, 0, 21}, {0x1B, 14, 0, 20},
        {0x1C, 14, 0, 19}, {0x1D, 14, 0, 18}, {0x1E, 14, 0, 17}, {0x1F, 14, 0, 16}, {0x10, 15, 0, 40},
        {0x11, 15, 0, 39}, {0x12, 15, 0, 38}, {0x13, 15, 0, 37}, {0x14, 15, 0, 36}, {0x15, 15, 0, 35},
        {0x16, 15, 0, 34}, {0x17, 15, 0, 33}, {0x18, 15, 0, 32}, {0x19, 15, 1, 14}, {0x1A, 15, 1, 13},
        {0x1B, 15, 1, 12}, {0x1C, 15, 1, 11}, {0x1D, 15, 1, 10}, {0x1E, 15, 1, 9},  {0x1F, 15, 1, 8},
        {0x10, 16, 1, 18}, {0x11, 16, 1, 17}, {0x12, 16, 1, 16}, {0x13, 16, 1, 15}, {0x14, 16, 6, 3},
        {0x15, 16, 16, 2}, {0x16, 16, 15, 2}, {0x17, 16, 14, 2}, {0x18, 16, 13, 2}, {0x19, 16, 12, 2},
        {0x1A, 16, 11, 2}, {0x1B, 16, 31, 1}, {0x1C, 16, 30, 1}, {0x1D, 16, 29, 1}, {0x1E, 16, 28, 1},
        {0x1F, 16, 27, 1},
    }};

    // A short code must never consume the prefix of a longer code. Include the
    // reserved end-of-block and escape prefixes in this invariant.
    static_assert([] {
        for (const auto& entry : kAcTable) {
            if (entry.bits < 2 || entry.bits > 16 || entry.code >= (1 << entry.bits)) return false;
            if ((entry.code >> (entry.bits - 2)) == 2) return false;
            if (entry.bits < 6 ? entry.code == 0 : (entry.code >> (entry.bits - 6)) == 1) return false;
            for (const auto& other : kAcTable) {
                if (&entry != &other && other.bits >= entry.bits &&
                    (other.code >> (other.bits - entry.bits)) == entry.code)
                    return false;
            }
        }
        return true;
    }());

    class BitReader {
    public:
        explicit BitReader(std::span<const std::byte> data) noexcept : data_(data) {}

        std::optional<std::uint32_t> peek(std::uint32_t n) noexcept {
            while (bits_left_ < n && word_idx_ * 2u + 1u < data_.size()) {
                const std::uint32_t w = rd16(data_, word_idx_ * 2u);
                ++word_idx_;
                buf_ = (buf_ << 16u) | w;
                bits_left_ += 16u;
            }
            if (bits_left_ < n) return std::nullopt;
            return static_cast<std::uint32_t>((buf_ >> (bits_left_ - n)) & ((std::uint64_t{1} << n) - 1u));
        }

        std::optional<std::uint32_t> read(std::uint32_t n) noexcept {
            const auto value = peek(n);
            if (!value) return std::nullopt;
            bits_left_ -= n;
            return value;
        }

    private:
        std::span<const std::byte> data_;
        std::size_t word_idx_ = 0;
        std::uint64_t buf_ = 0;
        std::uint32_t bits_left_ = 0;
    };

    static std::uint16_t rd16(std::span<const std::byte> data, std::size_t off) noexcept {
        return static_cast<std::uint16_t>(
            std::to_integer<std::uint8_t>(data[off]) |
            (static_cast<std::uint16_t>(std::to_integer<std::uint8_t>(data[off + 1u])) << 8u));
    }

    static std::int32_t sign_extend_10(std::uint32_t v) noexcept {
        return (v & 0x200u) != 0u ? static_cast<std::int32_t>(v | ~0x3FFu) : static_cast<std::int32_t>(v & 0x3FFu);
    }

    // Q15 cosine basis, floor(32768 * cos((2x+1)u*pi/16)), with DC scaled by 1/sqrt(2).
    static constexpr std::array<std::int16_t, 64> kBasis = {
        23170,  23170,  23170,  23170, 23170, 23170,  23170,  23170,  32138,  27245,  18204,  6392,   -6393,
        -18205, -27246, -32139, 30273, 12539, -12540, -30274, -30274, -12540, 12539,  30273,  27245,  -6393,
        -32139, -18205, 18204,  32138, 6392,  -27246, 23170,  -23171, -23171, 23170,  23170,  -23171, -23171,
        23170,  18204,  -32139, 6392,  27245, -27246, -6393,  32138,  -18205, 12539,  -30274, 30273,  -12540,
        -12540, 30273,  -30274, 12539, 6392,  -18205, 27245,  -32139, 32138,  -27246, 18204,  -6393};

    static std::int32_t wrap_signed(std::int32_t value, std::int32_t bits) noexcept {
        const auto sign = 1 << (bits - 1);
        return ((value + sign) & (2 * sign - 1)) - sign;
    }

    // Each pass transposes the result. Hardware truncates every product before summing,
    // with different precision on the two axes. A float IDCT loses the dark fade levels.
    using Block = std::array<std::int16_t, 64>;
    static Block transform(const Block& input, bool vertical) noexcept {
        Block result{};
        for (std::size_t column = 0; column < 8; ++column) {
            std::array<std::int32_t, 8> sums{};
            for (std::size_t frequency = 0; frequency < 8; ++frequency) {
                const std::int32_t value = input[frequency * 8 + column];
                if (!value) continue;
                for (std::size_t x = 0; x < 8; ++x) {
                    const std::int32_t scale = kBasis[frequency * 8 + x] >> (vertical ? 3 : 4);
                    sums[x] += (value * scale) >> 7;
                }
            }
            for (std::size_t x = 0; x < 8; ++x) {
                result[column * 8 + x] =
                    static_cast<std::int16_t>(vertical ? wrap_signed(sums[x] >> 4, 13)
                                                       : std::clamp((wrap_signed(sums[x], 17) + 128) >> 8, -128, 127));
            }
        }
        return result;
    }

    static std::int16_t coefficient(std::int32_t level, std::size_t pos, std::uint16_t qscale) noexcept {
        if (!qscale) return static_cast<std::int16_t>(level * 4);
        std::int32_t magnitude = std::abs(level) * kQuantTable[pos];
        if (pos) magnitude = (magnitude * qscale + (level < 0 ? 7 : 4)) >> 3;
        const std::int32_t odd = std::clamp(magnitude * 2 - 1, 0, 2047);
        return static_cast<std::int16_t>(level < 0 ? -odd : odd);
    }

    static std::expected<AcVlc, std::string_view> read_ac(BitReader& bits) noexcept {
        for (const auto& entry : kAcTable) {
            const auto code = bits.peek(entry.bits);
            if (!code) return std::unexpected("truncated MDEC code");
            if (*code != entry.code) continue;
            (void)bits.read(entry.bits);
            return entry;
        }
        return std::unexpected("invalid MDEC coefficient code");
    }

    static std::expected<void, std::string_view> decode_block(BitReader& bits, std::uint16_t qscale,
                                                              Block& output) noexcept {
        Block coeff{};
        const auto dc = bits.read(10);
        if (!dc) return std::unexpected("truncated MDEC code");
        coeff[0] = coefficient(sign_extend_10(*dc), 0, qscale);
        std::size_t idx = 0;
        // The compressed v2 stream has a mandatory two-bit terminator. Padding words
        // belong to the expanded run-level stream and cannot be skipped here.
        for (;;) {
            const auto next2 = bits.peek(2);
            if (!next2) return std::unexpected("truncated MDEC code");
            if (*next2 == 2) break;
            std::uint32_t run = 0;
            std::int32_t level = 0;
            const auto next6 = bits.peek(6);
            if (!next6) return std::unexpected("truncated MDEC code");
            if (*next6 == 1) {
                (void)bits.read(6);
                const auto esc_run = bits.read(6);
                const auto esc_level = bits.read(10);
                if (!esc_run || !esc_level) return std::unexpected("truncated MDEC code");
                run = *esc_run;
                level = sign_extend_10(*esc_level);
            } else {
                const auto code = read_ac(bits);
                if (!code) return std::unexpected(code.error());
                const auto sign = bits.read(1);
                if (!sign) return std::unexpected("truncated MDEC code");
                run = code->run;
                level = *sign ? -code->level : code->level;
            }
            idx += run + 1;
            if (idx >= coeff.size()) return std::unexpected("MDEC coefficient outside block");
            const std::size_t pos = qscale ? kZigZag[idx] : idx;
            coeff[pos] = coefficient(level, pos, qscale);
        }
        (void)bits.read(2);
        output = transform(transform(coeff, true), false);
        return {};
    }

    static std::byte channel(std::int32_t luma, std::int32_t chroma) noexcept {
        const auto value = (wrap_signed(luma * 256 + chroma, 17) + 128) >> 8;
        return static_cast<std::byte>(std::clamp(value + 128, 0, 255));
    }

    template <std::size_t kChannels>
    static void write_macroblock(std::span<std::byte> output, std::uint16_t width, std::uint16_t height,
                                 std::uint32_t bx, std::uint32_t by, const Block& cr, const Block& cb,
                                 const std::array<Block, 4>& y_blk) noexcept {
        static_assert(kChannels == 3u || kChannels == 4u);
        for (std::uint32_t ly = 0; ly < 16u; ++ly) {
            const std::uint32_t py = by + ly;
            if (py >= height) continue;
            for (std::uint32_t lx = 0; lx < 16u; ++lx) {
                const std::uint32_t px = bx + lx;
                if (px >= width) continue;
                const std::size_t sub = (ly >= 8u ? 2u : 0u) + (lx >= 8u ? 1u : 0u);
                const std::int32_t luma = y_blk[sub][(ly & 7u) * 8u + (lx & 7u)];
                const std::int32_t blue = cb[(ly >> 1u) * 8u + (lx >> 1u)];
                const std::int32_t red = cr[(ly >> 1u) * 8u + (lx >> 1u)];
                const std::size_t dst = (std::size_t{py} * width + px) * kChannels;
                output[dst] = channel(luma, 359 * red);
                output[dst + 1u] = channel(luma, -88 * blue + ((-183 * red) & ~31));
                output[dst + 2u] = channel(luma, 454 * blue);
                if constexpr (kChannels == 4u) output[dst + 3u] = std::byte{255};
            }
        }
    }

    template <std::size_t kChannels>
    static std::expected<void, std::string_view> decode_impl(std::span<const std::byte> bytes, std::uint16_t width,
                                                             std::uint16_t height,
                                                             std::span<std::byte> output) noexcept {
        if (width == 0u || height == 0u) return std::unexpected("invalid MDEC dimensions");
        if (output.size() != std::size_t{width} * height * kChannels)
            return std::unexpected("MDEC output buffer size mismatch");
        if (bytes.size() < 8u) return std::unexpected("truncated MDEC frame");
        const std::uint16_t qscale = rd16(bytes, 4u);
        const std::uint16_t version = rd16(bytes, 6u);
        if (qscale > 63u) return std::unexpected("invalid MDEC quantizer");
        if (version != 2u) return std::unexpected("unsupported MDEC bitstream version");

        BitReader bits(bytes.subspan(8u));
        const std::uint32_t mb_w = (std::uint32_t{width} + 15u) / 16u;
        const std::uint32_t mb_h = (std::uint32_t{height} + 15u) / 16u;

        Block cr{};
        Block cb{};
        std::array<Block, 4> y_blk{};

        // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
        for (std::uint32_t mx = 0; mx < mb_w; ++mx) {
            for (std::uint32_t my = 0; my < mb_h; ++my) {
                if (const auto res = decode_block(bits, qscale, cr); !res) return res;
                if (const auto res = decode_block(bits, qscale, cb); !res) return res;
                for (auto& block : y_blk) {
                    if (const auto res = decode_block(bits, qscale, block); !res) return res;
                }
                write_macroblock<kChannels>(output, width, height, mx * 16u, my * 16u, cr, cb, y_blk);
            }
        }
        return {};
    }
};

} // namespace bof3::legacy
