#include <bof3/assets/codecs/mdec.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

namespace bof3::assets::codecs::mdec {
namespace {

using core::byte;
using core::ByteSpan;
using core::i16;
using core::i32;
using core::i8;
using core::MutByteSpan;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kBlockDim = 8u;
constexpr usize kBlockSize = kBlockDim * kBlockDim;
constexpr usize kMacroblockDim = 16u;
constexpr usize kMacroblockMask = kMacroblockDim - 1u;
constexpr usize kBlockIndexMask = kBlockDim - 1u;
constexpr usize kLumaBlocksPerMb = 4u;
constexpr usize kQscaleOffset = 4u;
constexpr usize kVersionOffset = 6u;
constexpr u16 kMaxQscale = 63u;
constexpr u16 kVersion2 = 2u;
constexpr u16 kVersion3 = 3u;
constexpr u32 kWordBits = 16u;
constexpr u32 kByteBits = 8u;
constexpr u32 kMaxAcVlcBits = 16u;
constexpr u32 kEscapePrefixBits = 6u;
constexpr u32 kDcBits = 10u;
constexpr u32 kSignBit10 = 0x200u;
constexpr u32 kMask10 = 0x3FFu;
constexpr i32 kIdctVerticalShift = 3;
constexpr i32 kIdctHorizontalShift = 4;
constexpr i32 kIdctProductShift = 7;
constexpr i32 kIdctVerticalOutShift = 4;
constexpr i32 kIdctVerticalBits = 13;
constexpr i32 kIdctHorizontalBits = 17;
constexpr i32 kIdctBias = 128;
constexpr i32 kIdctOutShift = 8;
constexpr i32 kSignedByteMin = -128;
constexpr i32 kSignedByteMax = 127;
constexpr i32 kDcNullQscaleFactor = 4;
constexpr i32 kNegRoundOffset = 7;
constexpr i32 kPosRoundOffset = 4;
constexpr i32 kQuantShift = 3;
constexpr i32 kMaxDequant = 2047;
constexpr i32 kYcbcrLumaScale = 256;
constexpr i32 kYcbcrCrToR = 359;
constexpr i32 kYcbcrCbToG = -88;
constexpr i32 kYcbcrCrToG = -183;
constexpr i32 kYcbcrGreenAlignMask = ~31;
constexpr i32 kYcbcrCbToB = 454;
constexpr i32 kMaxChannel = 255;
constexpr byte kOpaqueAlpha{255};

constexpr std::array<u8, kBlockSize> kZigZag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

constexpr std::array<u8, kBlockSize> kQuantTable = {
    2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
    34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
    35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
};

// Q15 cosine basis, floor(32768 * cos((2x+1)u*pi/16)), with DC scaled by 1/sqrt(2).
constexpr std::array<i16, kBlockSize> kBasis = {
    23170,  23170,  23170,  23170, 23170, 23170,  23170,  23170,  32138,  27245,  18204,  6392,   -6393,
    -18205, -27246, -32139, 30273, 12539, -12540, -30274, -30274, -12540, 12539,  30273,  27245,  -6393,
    -32139, -18205, 18204,  32138, 6392,  -27246, 23170,  -23171, -23171, 23170,  23170,  -23171, -23171,
    23170,  18204,  -32139, 6392,  27245, -27246, -6393,  32138,  -18205, 12539,  -30274, 30273,  -12540,
    -12540, 30273,  -30274, 12539, 6392,  -18205, 27245,  -32139, 32138,  -27246, 18204,  -6393,
};

struct AcVlc {
    u16 code;
    u8 bits;
    u8 run;
    i8 level;
};

constexpr std::array<AcVlc, 111> kAcTable = {{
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

static_assert([] {
    for (const auto& entry : kAcTable) {
        if (entry.bits < 2 || entry.bits > kMaxAcVlcBits || entry.code >= (1 << entry.bits)) return false;
        if ((entry.code >> (entry.bits - 2)) == 2) return false;
        if (entry.bits < kEscapePrefixBits ? entry.code == 0 : (entry.code >> (entry.bits - kEscapePrefixBits)) == 1) {
            return false;
        }
        for (const auto& other : kAcTable) {
            if (&entry != &other && other.bits >= entry.bits && (other.code >> (other.bits - entry.bits)) == entry.code)
                return false;
        }
    }
    return true;
}());

struct DcVlc {
    u16 code;
    u8 bits;
    u8 size;
};

// MPEG-1 luminance & chrominance DC size VLC tables for MDEC v3 streams.
constexpr std::array<DcVlc, 9> kDcLumaTable = {{
    {0x04, 3, 0},
    {0x00, 2, 1},
    {0x01, 2, 2},
    {0x05, 3, 3},
    {0x06, 3, 4},
    {0x0E, 4, 5},
    {0x1E, 5, 6},
    {0x3E, 6, 7},
    {0x7E, 7, 8},
}};

constexpr std::array<DcVlc, 9> kDcChromaTable = {{
    {0x00, 2, 0},
    {0x01, 2, 1},
    {0x02, 2, 2},
    {0x06, 3, 3},
    {0x0E, 4, 4},
    {0x1E, 5, 5},
    {0x3E, 6, 6},
    {0x7E, 7, 7},
    {0xFE, 8, 8},
}};

[[nodiscard]] u16 ReadLe16(ByteSpan data, usize off) noexcept {
    return static_cast<u16>(std::to_integer<u8>(data[off]) |
                            (static_cast<u16>(std::to_integer<u8>(data[off + 1u])) << kByteBits));
}

[[nodiscard]] i32 SignExtend10(u32 v) noexcept {
    return (v & kSignBit10) != 0u ? static_cast<i32>(v | ~kMask10) : static_cast<i32>(v & kMask10);
}

[[nodiscard]] i32 WrapSigned(i32 value, i32 bits) noexcept {
    const i32 sign = 1 << (bits - 1);
    return ((value + sign) & (2 * sign - 1)) - sign;
}

class BitReader {
public:
    explicit BitReader(ByteSpan data) noexcept : m_data(data) {}

    [[nodiscard]] std::optional<u32> Peek(u32 n) noexcept {
        while (m_bits_left < n && m_word_idx * 2u + 1u < m_data.size()) {
            const u32 w = ReadLe16(m_data, m_word_idx * 2u);
            ++m_word_idx;
            m_buf = (m_buf << kWordBits) | w;
            m_bits_left += kWordBits;
        }
        if (m_bits_left < n) return std::nullopt;
        return static_cast<u32>((m_buf >> (m_bits_left - n)) & ((u64{1} << n) - 1u));
    }

    [[nodiscard]] std::optional<u32> Read(u32 n) noexcept {
        const auto value = Peek(n);
        if (!value) return std::nullopt;
        m_bits_left -= n;
        return value;
    }

private:
    ByteSpan m_data;
    usize m_word_idx = 0u;
    u64 m_buf = 0u;
    u32 m_bits_left = 0u;
};

using Block = std::array<i16, kBlockSize>;

[[nodiscard]] Block TransformAxis(const Block& input, bool vertical) noexcept {
    Block result{};
    for (usize column = 0u; column < kBlockDim; ++column) {
        std::array<i32, kBlockDim> sums{};
        for (usize frequency = 0u; frequency < kBlockDim; ++frequency) {
            const i32 value = input[frequency * kBlockDim + column];
            if (value == 0) continue;
            for (usize x = 0u; x < kBlockDim; ++x) {
                const i32 scale =
                    kBasis[frequency * kBlockDim + x] >> (vertical ? kIdctVerticalShift : kIdctHorizontalShift);
                sums[x] += (value * scale) >> kIdctProductShift;
            }
        }
        for (usize x = 0u; x < kBlockDim; ++x) {
            result[column * kBlockDim + x] = static_cast<i16>(
                vertical ? WrapSigned(sums[x] >> kIdctVerticalOutShift, kIdctVerticalBits)
                         : std::clamp((WrapSigned(sums[x], kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift,
                                      kSignedByteMin, kSignedByteMax));
        }
    }
    return result;
}

[[nodiscard]] i16 DequantizeCoefficient(i32 level, usize pos, u16 qscale) noexcept {
    if (qscale == 0u) return static_cast<i16>(level * kDcNullQscaleFactor);
    i32 magnitude = std::abs(level) * kQuantTable[pos];
    if (pos != 0u) {
        magnitude = (magnitude * qscale + (level < 0 ? kNegRoundOffset : kPosRoundOffset)) >> kQuantShift;
    }
    const i32 odd = std::clamp(magnitude * 2 - 1, 0, kMaxDequant);
    return static_cast<i16>(level < 0 ? -odd : odd);
}

[[nodiscard]] std::expected<AcVlc, std::string_view> ReadAc(BitReader& bits) noexcept {
    for (const auto& entry : kAcTable) {
        const auto code = bits.Peek(entry.bits);
        if (!code) return std::unexpected("truncated MDEC code");
        if (*code != entry.code) continue;
        (void)bits.Read(entry.bits);
        return entry;
    }
    return std::unexpected("invalid MDEC coefficient code");
}

[[nodiscard]] std::expected<i32, std::string_view> ReadDcDeltaV3(BitReader& bits, bool luma) noexcept {
    const auto& table = luma ? kDcLumaTable : kDcChromaTable;
    for (const auto& entry : table) {
        const auto code = bits.Peek(entry.bits);
        if (!code) return std::unexpected("truncated MDEC v3 DC code");
        if (*code != entry.code) continue;
        (void)bits.Read(entry.bits);
        if (entry.size == 0u) return 0;
        const auto extra = bits.Read(entry.size);
        if (!extra) return std::unexpected("truncated MDEC v3 DC value");
        const i32 half = 1 << (entry.size - 1u);
        const auto raw = static_cast<i32>(*extra);
        return raw < half ? (raw - (2 * half - 1)) : raw;
    }
    return std::unexpected("invalid MDEC v3 DC code");
}

[[nodiscard]] std::expected<void, std::string_view> DecodeBlock(BitReader& bits, u16 qscale, u16 version, bool luma,
                                                                i32& dc_predictor, Block& output) noexcept {
    Block coeff{};
    if (version == kVersion3) {
        const auto delta = ReadDcDeltaV3(bits, luma);
        if (!delta) return std::unexpected(delta.error());
        dc_predictor += *delta;
        coeff[0] = DequantizeCoefficient(dc_predictor, 0u, qscale);
    } else {
        const auto dc = bits.Read(kDcBits);
        if (!dc) return std::unexpected("truncated MDEC code");
        coeff[0] = DequantizeCoefficient(SignExtend10(*dc), 0u, qscale);
    }

    usize idx = 0u;
    for (;;) {
        const auto next2 = bits.Peek(2u);
        if (!next2) return std::unexpected("truncated MDEC code");
        if (*next2 == 2u) break;
        u32 run = 0u;
        i32 level = 0;
        const auto next6 = bits.Peek(kEscapePrefixBits);
        if (!next6) return std::unexpected("truncated MDEC code");
        if (*next6 == 1u) {
            (void)bits.Read(kEscapePrefixBits);
            const auto esc_run = bits.Read(kEscapePrefixBits);
            const auto esc_level = bits.Read(kDcBits);
            if (!esc_run || !esc_level) return std::unexpected("truncated MDEC code");
            run = *esc_run;
            level = SignExtend10(*esc_level);
        } else {
            const auto code = ReadAc(bits);
            if (!code) return std::unexpected(code.error());
            const auto sign = bits.Read(1u);
            if (!sign) return std::unexpected("truncated MDEC code");
            run = code->run;
            level = *sign != 0u ? -code->level : code->level;
        }
        idx += run + 1u;
        if (idx >= coeff.size()) return std::unexpected("MDEC coefficient outside block");
        const usize pos = qscale != 0u ? kZigZag[idx] : idx;
        coeff[pos] = DequantizeCoefficient(level, pos, qscale);
    }
    (void)bits.Read(2u);
    output = TransformAxis(TransformAxis(coeff, true), false);
    return {};
}

[[nodiscard]] byte ColorChannel(i32 luma, i32 chroma) noexcept {
    const i32 value = (WrapSigned(luma * kYcbcrLumaScale + chroma, kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift;
    return static_cast<byte>(std::clamp(value + kIdctBias, 0, kMaxChannel));
}

template <usize kChannels>
void WriteMacroblock(MutByteSpan output, u16 width, u16 height, u32 bx, u32 by, const Block& cr, const Block& cb,
                     const std::array<Block, kLumaBlocksPerMb>& y_blk) noexcept {
    static_assert(kChannels == kRgbChannels || kChannels == kRgbaChannels);
    for (u32 ly = 0u; ly < static_cast<u32>(kMacroblockDim); ++ly) {
        const u32 py = by + ly;
        if (py >= height) continue;
        for (u32 lx = 0u; lx < static_cast<u32>(kMacroblockDim); ++lx) {
            const u32 px = bx + lx;
            if (px >= width) continue;
            const usize sub = (ly >= kBlockDim ? 2u : 0u) + (lx >= kBlockDim ? 1u : 0u);
            const i32 luma = y_blk[sub][(ly & kBlockIndexMask) * kBlockDim + (lx & kBlockIndexMask)];
            const i32 blue = cb[(ly >> 1u) * kBlockDim + (lx >> 1u)];
            const i32 red = cr[(ly >> 1u) * kBlockDim + (lx >> 1u)];
            const usize dst = (usize{py} * width + px) * kChannels;
            output[dst] = ColorChannel(luma, kYcbcrCrToR * red);
            output[dst + 1u] = ColorChannel(luma, kYcbcrCbToG * blue + ((kYcbcrCrToG * red) & kYcbcrGreenAlignMask));
            output[dst + 2u] = ColorChannel(luma, kYcbcrCbToB * blue);
            if constexpr (kChannels == kRgbaChannels) output[dst + kRgbChannels] = kOpaqueAlpha;
        }
    }
}

template <usize kChannels>
std::expected<void, std::string_view> DecodeImpl(ByteSpan bytes, u16 width, u16 height, MutByteSpan output) noexcept {
    if (width == 0u || height == 0u) return std::unexpected("invalid MDEC dimensions");
    if (output.size() != usize{width} * height * kChannels) return std::unexpected("MDEC output buffer size mismatch");
    if (bytes.size() < kHeaderBytes) return std::unexpected("truncated MDEC frame");
    const u16 qscale = ReadLe16(bytes, kQscaleOffset);
    const u16 version = ReadLe16(bytes, kVersionOffset);
    if (qscale > kMaxQscale) return std::unexpected("invalid MDEC quantizer");
    if (version != kVersion2 && version != kVersion3) return std::unexpected("unsupported MDEC bitstream version");

    BitReader bits(bytes.subspan(kHeaderBytes));
    const u32 mb_w = (u32{width} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);
    const u32 mb_h = (u32{height} + static_cast<u32>(kMacroblockMask)) / static_cast<u32>(kMacroblockDim);

    Block cr{};
    Block cb{};
    std::array<Block, kLumaBlocksPerMb> y_blk{};
    i32 dc_cr = 0;
    i32 dc_cb = 0;
    i32 dc_y = 0;

    // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
    for (u32 mx = 0u; mx < mb_w; ++mx) {
        for (u32 my = 0u; my < mb_h; ++my) {
            if (const auto res = DecodeBlock(bits, qscale, version, false, dc_cr, cr); !res) return res;
            if (const auto res = DecodeBlock(bits, qscale, version, false, dc_cb, cb); !res) return res;
            for (auto& block : y_blk) {
                if (const auto res = DecodeBlock(bits, qscale, version, true, dc_y, block); !res) return res;
            }
            WriteMacroblock<kChannels>(output, width, height, mx * static_cast<u32>(kMacroblockDim),
                                       my * static_cast<u32>(kMacroblockDim), cr, cb, y_blk);
        }
    }
    return {};
}

} // namespace

std::expected<void, std::string_view> DecodeFrame(ByteSpan bitstream, u16 width, u16 height,
                                                  MutByteSpan out_rgba) noexcept {
    return DecodeImpl<kRgbaChannels>(bitstream, width, height, out_rgba);
}

std::expected<void, std::string_view> DecodeFrameRgb24(ByteSpan bitstream, u16 width, u16 height,
                                                       MutByteSpan out_rgb) noexcept {
    return DecodeImpl<kRgbChannels>(bitstream, width, height, out_rgb);
}

} // namespace bof3::assets::codecs::mdec
