#include <bof3/assets/codecs/mdec.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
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
constexpr u32 kAcFastBits = 9u; // 8-bit max short VLC code + 1 sign bit folded into LUT.
constexpr u32 kAcFastShift = kMaxAcVlcBits - kAcFastBits;
constexpr u32 kAcFastLutSize = 1u << kAcFastBits;
constexpr u32 kDcLutBits = 8u;
constexpr u32 kDcLutSize = 1u << kDcLutBits;
constexpr u32 kAcLongBits = 10u;
constexpr u32 kAcLongLutSize = 1u << kAcLongBits;
constexpr u32 kAcLongPrefixCount = 8u;
constexpr u32 kAcFastEnsureBits = 24u;
constexpr u32 kRefillThresholdBits = 48u;
constexpr u32 kEscapePrefixBits = 6u;
constexpr u32 kEscapePrefixCode = 1u;
constexpr u32 kEscapeTotalBits = 16u;
constexpr u32 kEobCode = 2u;
constexpr u32 kEobBits = 2u;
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
constexpr i32 kYcbcrCrToR = 359;
constexpr i32 kYcbcrCbToG = -88;
constexpr i32 kYcbcrCrToG = -183;
constexpr i32 kYcbcrGreenAlignMask = ~31;
constexpr i32 kYcbcrCbToB = 454;
constexpr i32 kMaxChannel = 255;
constexpr i32 kWrapModMask = 511;
constexpr usize kWrapClampLutSize = 513u; // [0..511] + carry (0 or 1).
constexpr u32 kOpaqueAlphaU32 = 0xFF000000u;
constexpr usize kDcTableSize = 9u;
constexpr usize kWordPairBytes = 4u;
constexpr u32 kWordPairBits = 32u;
constexpr u32 kBitBufBits = 64u;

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

enum class AcKind : u8 {
    Invalid = 0u,
    Eob = 1u,
    Escape = 2u,
    Short = 3u,
    Long = 4u,
};

struct AcLutEntry {
    u8 bits = 0u;
    u8 run = 0u;
    i8 level = 0;
    AcKind kind = AcKind::Invalid;
};

struct DcLutEntry {
    u8 bits = 0u;
    u8 size = 0u;
};

consteval std::array<AcLutEntry, kAcFastLutSize> BuildAcFastLut() {
    std::array<AcLutEntry, kAcFastLutSize> lut{};
    for (u32 i = 0u; i < kAcLongPrefixCount; ++i) {
        lut[i] = AcLutEntry{0u, 0u, 0, AcKind::Long};
    }
    const u32 esc_base = kEscapePrefixCode << (kAcFastBits - kEscapePrefixBits);
    const u32 esc_span = 1u << (kAcFastBits - kEscapePrefixBits);
    for (u32 i = 0u; i < esc_span; ++i) {
        lut[esc_base + i] = AcLutEntry{static_cast<u8>(kEscapePrefixBits), 0u, 0, AcKind::Escape};
    }
    const u32 eob_base = kEobCode << (kAcFastBits - kEobBits);
    const u32 eob_span = 1u << (kAcFastBits - kEobBits);
    for (u32 i = 0u; i < eob_span; ++i) {
        lut[eob_base + i] = AcLutEntry{static_cast<u8>(kEobBits), 0u, 0, AcKind::Eob};
    }
    for (const auto& entry : kAcTable) {
        if (entry.bits >= kAcFastBits) continue;
        const u32 shift = kAcFastBits - entry.bits;
        const u32 sign_mask = 1u << (shift - 1u);
        const u32 base = u32{entry.code} << shift;
        const u32 span = 1u << shift;
        for (u32 i = 0u; i < span; ++i) {
            const bool neg = (i & sign_mask) != 0u;
            lut[base + i] = AcLutEntry{static_cast<u8>(entry.bits + 1u), entry.run,
                                       static_cast<i8>(neg ? -entry.level : entry.level), AcKind::Short};
        }
    }
    return lut;
}

consteval std::array<AcLutEntry, kAcLongLutSize> BuildAcLongLut() {
    std::array<AcLutEntry, kAcLongLutSize> lut{};
    for (const auto& entry : kAcTable) {
        if (entry.bits < kAcFastBits) continue;
        const u32 shift = kMaxAcVlcBits - entry.bits;
        const u32 base = u32{entry.code} << shift;
        const u32 span = 1u << shift;
        for (u32 i = 0u; i < span; ++i) {
            lut[base + i] = AcLutEntry{entry.bits, entry.run, entry.level, AcKind::Short};
        }
    }
    return lut;
}

consteval std::array<DcLutEntry, kDcLutSize> BuildDcLut(const std::array<DcVlc, kDcTableSize>& table) {
    std::array<DcLutEntry, kDcLutSize> lut{};
    for (const auto& entry : table) {
        const u32 shift = kDcLutBits - entry.bits;
        const u32 base = u32{entry.code} << shift;
        const u32 span = 1u << shift;
        for (u32 i = 0u; i < span; ++i) {
            lut[base + i] = DcLutEntry{entry.bits, entry.size};
        }
    }
    return lut;
}

// Branchless clamp for ((WrapSigned(luma*256 + chroma, 17) + 128) >> 8) + 128.
// Index is ((luma + (chroma >> 8)) & 511) + ((chroma >> 7) & 1), spanning [0, 512].
consteval std::array<u8, kWrapClampLutSize> BuildWrapClampLut() {
    std::array<u8, kWrapClampLutSize> lut{};
    for (usize i = 0u; i < lut.size(); ++i) {
        lut[i] = static_cast<u8>(std::clamp(static_cast<i32>(i) - kIdctBias, 0, kMaxChannel));
    }
    return lut;
}

constexpr auto kAcFastLut = BuildAcFastLut();
constexpr auto kAcLongLut = BuildAcLongLut();
constexpr auto kDcLumaLut = BuildDcLut(kDcLumaTable);
constexpr auto kDcChromaLut = BuildDcLut(kDcChromaTable);
constexpr auto kWrapClampLut = BuildWrapClampLut();

static_assert([] {
    for (const auto& entry : kAcTable) {
        if (entry.bits < kAcFastBits) {
            const u32 shift = kAcFastBits - entry.bits;
            const u32 idx_pos = u32{entry.code} << shift;
            const u32 idx_neg = idx_pos | (1u << (shift - 1u));
            const auto& pos = kAcFastLut[idx_pos];
            const auto& neg = kAcFastLut[idx_neg];
            if (pos.kind != AcKind::Short || pos.bits != entry.bits + 1u || pos.run != entry.run ||
                pos.level != entry.level) {
                return false;
            }
            if (neg.kind != AcKind::Short || neg.bits != entry.bits + 1u || neg.run != entry.run ||
                neg.level != -entry.level) {
                return false;
            }
        } else {
            const u32 idx = u32{entry.code} << (kMaxAcVlcBits - entry.bits);
            if (idx >= kAcLongLutSize || kAcFastLut[idx >> kAcFastShift].kind != AcKind::Long) return false;
            const auto& slot = kAcLongLut[idx];
            if (slot.kind != AcKind::Short || slot.bits != entry.bits || slot.run != entry.run ||
                slot.level != entry.level) {
                return false;
            }
        }
    }
    for (const auto& entry : kDcLumaTable) {
        const auto& slot = kDcLumaLut[u32{entry.code} << (kDcLutBits - entry.bits)];
        if (slot.bits != entry.bits || slot.size != entry.size) return false;
    }
    return std::ranges::all_of(kDcChromaTable, [](const auto& entry) {
        const auto& slot = kDcChromaLut[u32{entry.code} << (kDcLutBits - entry.bits)];
        return slot.bits == entry.bits && slot.size == entry.size;
    });
}());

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
    explicit BitReader(ByteSpan data) noexcept : m_ptr(data.data()), m_end(data.data() + (data.size() & ~usize{1u})) {}

    void Refill() noexcept {
        while (m_bits_left <= kWordBits * 2u && m_ptr + kWordPairBytes <= m_end) {
            const u32 w0 = static_cast<u32>(std::to_integer<u8>(m_ptr[0])) |
                           (static_cast<u32>(std::to_integer<u8>(m_ptr[1])) << kByteBits);
            const u32 w1 = static_cast<u32>(std::to_integer<u8>(m_ptr[2])) |
                           (static_cast<u32>(std::to_integer<u8>(m_ptr[3])) << kByteBits);
            m_ptr += kWordPairBytes;
            const u64 word32 = (u64{w0} << kWordBits) | w1;
            m_buf |= word32 << (kWordPairBits - m_bits_left);
            m_bits_left += kWordPairBits;
        }
        while (m_bits_left <= kRefillThresholdBits && m_ptr < m_end) {
            const u32 w = static_cast<u32>(std::to_integer<u8>(m_ptr[0])) |
                          (static_cast<u32>(std::to_integer<u8>(m_ptr[1])) << kByteBits);
            m_ptr += 2u;
            m_buf |= u64{w} << (kRefillThresholdBits - m_bits_left);
            m_bits_left += kWordBits;
        }
    }

    [[nodiscard]] bool Ensure(u32 n) noexcept {
        if (m_bits_left < n) Refill();
        return m_bits_left >= n;
    }

    [[nodiscard]] u32 PeekUnchecked(u32 n) const noexcept {
        return (n == 0u || n > kBitBufBits) ? 0u : static_cast<u32>(m_buf >> (kBitBufBits - n));
    }

    void Consume(u32 n) noexcept {
        m_buf <<= n;
        m_bits_left -= n;
    }

    [[nodiscard]] std::optional<u32> Peek(u32 n) noexcept {
        if (!Ensure(n)) return std::nullopt;
        return PeekUnchecked(n);
    }

    [[nodiscard]] std::optional<u32> Read(u32 n) noexcept {
        if (!Ensure(n)) return std::nullopt;
        const u32 value = PeekUnchecked(n);
        Consume(n);
        return value;
    }

private:
    const byte* m_ptr = nullptr;
    const byte* m_end = nullptr;
    u64 m_buf = 0u;
    u32 m_bits_left = 0u;
};

using Block = std::array<i16, kBlockSize>;

template <i32 kShift> consteval std::array<i32, kBlockSize> BuildShiftedBasis() {
    std::array<i32, kBlockSize> out{};
    for (usize i = 0u; i < kBlockSize; ++i) out[i] = i32{kBasis[i]} >> kShift;
    return out;
}

constexpr auto kVertBasis = BuildShiftedBasis<kIdctVerticalShift>();
constexpr auto kHorizBasis = BuildShiftedBasis<kIdctHorizontalShift>();

[[nodiscard]] i16 ClampIdctPixel(i32 sum) noexcept {
    return static_cast<i16>(std::clamp((WrapSigned(sum, kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift,
                                       kSignedByteMin, kSignedByteMax));
}

// Separable sparse-column 2D IDCT using pre-shifted contiguous basis rows.
// Visits only set bits in col_rows (column-major bitmask), skipping coeff zeroing and empty frequencies.
void Idct2d(const Block& coeff, u8 nonzero_cols, u64 col_rows, Block& output) noexcept {
    if (nonzero_cols == 1u) {
        std::array<i32, kBlockDim> vert{};
        u32 rows = static_cast<u32>(col_rows & 0xFFu);
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const i32 v = coeff[freq * kBlockDim];
            const i32* v_row = kVertBasis.data() + freq * kBlockDim;
            for (usize y = 0u; y < kBlockDim; ++y) vert[y] += (v * v_row[y]) >> kIdctProductShift;
        }
        constexpr i32 h_scale = kHorizBasis[0];
        for (usize y = 0u; y < kBlockDim; ++y) {
            const i32 v = WrapSigned(vert[y] >> kIdctVerticalOutShift, kIdctVerticalBits);
            const i16 px = ClampIdctPixel((v * h_scale) >> kIdctProductShift);
            const usize base = y * kBlockDim;
            for (usize x = 0u; x < kBlockDim; ++x) output[base + x] = px;
        }
        return;
    }

    std::array<std::array<i32, kBlockDim>, kBlockDim> sums{};
    u32 cols = nonzero_cols;
    while (cols != 0u) {
        const auto col = static_cast<usize>(std::countr_zero(cols));
        cols &= cols - 1u;
        const i32* h_row = kHorizBasis.data() + col * kBlockDim;
        u32 rows = static_cast<u32>((col_rows >> (col * kBlockDim)) & 0xFFu);
        if (rows == 1u) {
            const i32 v_dc = WrapSigned(
                ((i32{coeff[col]} * kVertBasis[0]) >> kIdctProductShift) >> kIdctVerticalOutShift, kIdctVerticalBits);
            std::array<i32, kBlockDim> h_line{};
            for (usize x = 0u; x < kBlockDim; ++x) h_line[x] = (v_dc * h_row[x]) >> kIdctProductShift;
            for (usize y = 0u; y < kBlockDim; ++y) {
                for (usize x = 0u; x < kBlockDim; ++x) sums[y][x] += h_line[x];
            }
            continue;
        }
        std::array<i32, kBlockDim> vert{};
        while (rows != 0u) {
            const auto freq = static_cast<usize>(std::countr_zero(rows));
            rows &= rows - 1u;
            const i32 v = coeff[freq * kBlockDim + col];
            const i32* v_row = kVertBasis.data() + freq * kBlockDim;
            for (usize y = 0u; y < kBlockDim; ++y) vert[y] += (v * v_row[y]) >> kIdctProductShift;
        }
        for (usize y = 0u; y < kBlockDim; ++y) {
            const i32 v = WrapSigned(vert[y] >> kIdctVerticalOutShift, kIdctVerticalBits);
            for (usize x = 0u; x < kBlockDim; ++x) sums[y][x] += (v * h_row[x]) >> kIdctProductShift;
        }
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        const usize base = y * kBlockDim;
        for (usize x = 0u; x < kBlockDim; ++x) output[base + x] = ClampIdctPixel(sums[y][x]);
    }
}

[[nodiscard]] i16 DcOnlyPixel(i16 dc) noexcept {
    constexpr i32 v_scale = kBasis[0] >> kIdctVerticalShift;
    constexpr i32 h_scale = kBasis[0] >> kIdctHorizontalShift;
    const i32 v_out =
        WrapSigned(((i32{dc} * v_scale) >> kIdctProductShift) >> kIdctVerticalOutShift, kIdctVerticalBits);
    const i32 h_out = (v_out * h_scale) >> kIdctProductShift;
    return static_cast<i16>(std::clamp((WrapSigned(h_out, kIdctHorizontalBits) + kIdctBias) >> kIdctOutShift,
                                       kSignedByteMin, kSignedByteMax));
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

enum class AcStatus : u8 {
    Symbol = 0u,
    Eob = 1u,
    Error = 2u,
};

[[nodiscard]] AcStatus ReadAcSlow(BitReader& bits, u32& run, i32& level, std::string_view& err) noexcept {
    for (const auto& entry : kAcTable) {
        const auto code = bits.Peek(entry.bits);
        if (!code) {
            err = "truncated MDEC code";
            return AcStatus::Error;
        }
        if (*code != entry.code) continue;
        bits.Consume(entry.bits);
        const auto sign = bits.Read(1u);
        if (!sign) {
            err = "truncated MDEC code";
            return AcStatus::Error;
        }
        run = entry.run;
        level = *sign != 0u ? -entry.level : entry.level;
        return AcStatus::Symbol;
    }
    err = "invalid MDEC coefficient code";
    return AcStatus::Error;
}

[[nodiscard]] AcStatus DecodeAcSlow(BitReader& bits, u32& run, i32& level, std::string_view& err) noexcept {
    const auto next2 = bits.Peek(kEobBits);
    if (!next2) {
        err = "truncated MDEC code";
        return AcStatus::Error;
    }
    if (*next2 == kEobCode) {
        bits.Consume(kEobBits);
        return AcStatus::Eob;
    }
    const auto next6 = bits.Peek(kEscapePrefixBits);
    if (!next6) {
        err = "truncated MDEC code";
        return AcStatus::Error;
    }
    if (*next6 == kEscapePrefixCode) {
        bits.Consume(kEscapePrefixBits);
        const auto esc_run = bits.Read(kEscapePrefixBits);
        const auto esc_level = bits.Read(kDcBits);
        if (!esc_run || !esc_level) {
            err = "truncated MDEC code";
            return AcStatus::Error;
        }
        run = *esc_run;
        level = SignExtend10(*esc_level);
        return AcStatus::Symbol;
    }
    return ReadAcSlow(bits, run, level, err);
}

[[nodiscard]] AcStatus DecodeAcFast(BitReader& bits, u32& run, i32& level, std::string_view& err) noexcept {
    const u32 peek16 = bits.PeekUnchecked(kMaxAcVlcBits);
    const AcLutEntry fast = kAcFastLut[peek16 >> kAcFastShift];
    if (fast.kind == AcKind::Short) {
        bits.Consume(fast.bits);
        run = fast.run;
        level = fast.level;
        return AcStatus::Symbol;
    }
    if (fast.kind == AcKind::Eob) {
        bits.Consume(kEobBits);
        return AcStatus::Eob;
    }
    if (fast.kind == AcKind::Long) {
        const AcLutEntry entry = kAcLongLut[peek16];
        if (entry.kind != AcKind::Short) {
            err = "invalid MDEC coefficient code";
            return AcStatus::Error;
        }
        bits.Consume(entry.bits);
        const u32 sign = bits.PeekUnchecked(1u);
        bits.Consume(1u);
        run = entry.run;
        level = sign != 0u ? -entry.level : entry.level;
        return AcStatus::Symbol;
    }
    if (fast.kind == AcKind::Escape) {
        bits.Consume(kEscapePrefixBits);
        const u32 esc = bits.PeekUnchecked(kEscapeTotalBits);
        bits.Consume(kEscapeTotalBits);
        run = esc >> kDcBits;
        level = SignExtend10(esc & kMask10);
        return AcStatus::Symbol;
    }
    err = "invalid MDEC coefficient code";
    return AcStatus::Error;
}

[[nodiscard]] i32 DecodeDcExtra(i32 raw, u8 size) noexcept {
    const i32 half = 1 << (size - 1u);
    return raw < half ? (raw - (2 * half - 1)) : raw;
}

[[nodiscard]] std::expected<i32, std::string_view> ReadDcDeltaV3(BitReader& bits, bool luma) noexcept {
    if (bits.Ensure(kWordBits)) {
        const auto& lut = luma ? kDcLumaLut : kDcChromaLut;
        const DcLutEntry entry = lut[bits.PeekUnchecked(kDcLutBits)];
        if (entry.bits == 0u) return std::unexpected("invalid MDEC v3 DC code");
        bits.Consume(entry.bits);
        if (entry.size == 0u) return 0;
        const auto raw = static_cast<i32>(bits.PeekUnchecked(entry.size));
        bits.Consume(entry.size);
        return DecodeDcExtra(raw, entry.size);
    }
    const auto& table = luma ? kDcLumaTable : kDcChromaTable;
    for (const auto& entry : table) {
        const auto code = bits.Peek(entry.bits);
        if (!code) return std::unexpected("truncated MDEC v3 DC code");
        if (*code != entry.code) continue;
        bits.Consume(entry.bits);
        if (entry.size == 0u) return 0;
        const auto extra = bits.Read(entry.size);
        if (!extra) return std::unexpected("truncated MDEC v3 DC value");
        return DecodeDcExtra(static_cast<i32>(*extra), entry.size);
    }
    return std::unexpected("invalid MDEC v3 DC code");
}

[[nodiscard]] i16 DequantizeAc(i32 level, usize pos, u16 qscale) noexcept {
    if (qscale == 0u) return static_cast<i16>(level * kDcNullQscaleFactor);
    const i32 mag = ((std::abs(level) * kQuantTable[pos]) * qscale + (level < 0 ? kNegRoundOffset : kPosRoundOffset)) >>
                    kQuantShift;
    const i32 odd = std::clamp(mag * 2 - 1, 0, kMaxDequant);
    return static_cast<i16>(level < 0 ? -odd : odd);
}

// Returns true when the block is DC-only (pixel value written to dc_pixel, output untouched).
[[nodiscard]] std::expected<bool, std::string_view> DecodeBlock(BitReader& bits, u16 qscale, u16 version, bool luma,
                                                                i32& dc_predictor, i16& dc_pixel,
                                                                Block& output) noexcept {
    i16 dc_coeff = 0;
    if (version == kVersion3) {
        const auto delta = ReadDcDeltaV3(bits, luma);
        if (!delta) return std::unexpected(delta.error());
        dc_predictor += *delta;
        dc_coeff = DequantizeCoefficient(dc_predictor, 0u, qscale);
    } else {
        const auto dc = bits.Read(kDcBits);
        if (!dc) return std::unexpected("truncated MDEC code");
        dc_coeff = DequantizeCoefficient(SignExtend10(*dc), 0u, qscale);
    }

    // Fast path: 64%+ of movie blocks terminate immediately with EOB (no AC coefficients).
    u32 run = 0u;
    i32 level = 0;
    std::string_view err{};
    const AcStatus first =
        bits.Ensure(kAcFastEnsureBits) ? DecodeAcFast(bits, run, level, err) : DecodeAcSlow(bits, run, level, err);
    if (first == AcStatus::Error) return std::unexpected(err);
    if (first == AcStatus::Eob) {
        dc_pixel = DcOnlyPixel(dc_coeff);
        return true;
    }

    // Uninitialized coeff storage; only entries with their bit set in col_rows are read.
    Block coeff;
    coeff[0] = dc_coeff;
    u64 col_rows = dc_coeff != 0 ? 1u : 0u;
    u8 nonzero_cols = dc_coeff != 0 ? 1u : 0u;

    usize idx = 0u;
    for (;;) {
        idx += run + 1u;
        if (idx >= coeff.size()) return std::unexpected("MDEC coefficient outside block");
        const usize pos = qscale != 0u ? kZigZag[idx] : idx;
        const i16 dq = DequantizeAc(level, pos, qscale);
        if (dq != 0) {
            coeff[pos] = dq;
            const usize col = pos & kBlockIndexMask;
            const usize row = pos >> 3u;
            nonzero_cols |= static_cast<u8>(1u << col);
            col_rows |= u64{1} << (col * kBlockDim + row);
        }
        const AcStatus more =
            bits.Ensure(kAcFastEnsureBits) ? DecodeAcFast(bits, run, level, err) : DecodeAcSlow(bits, run, level, err);
        if (more == AcStatus::Error) return std::unexpected(err);
        if (more == AcStatus::Eob) break;
    }
    if (nonzero_cols == 0u) {
        dc_pixel = 0;
        return true;
    }
    Idct2d(coeff, nonzero_cols, col_rows, output);
    return false;
}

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
        (chroma_r >> kIdctOutShift) + 256,
        (chroma_g >> kIdctOutShift) + 256,
        (chroma_b >> kIdctOutShift) + 256,
        kWrapClampLut.data() + ((chroma_r >> 7) & 1),
        kWrapClampLut.data() + ((chroma_g >> 7) & 1),
        kWrapClampLut.data() + ((chroma_b >> 7) & 1),
    };
}

[[nodiscard]] u32 PackRgbaLut(i32 luma, const ChromaParams& c) noexcept {
    const u32 r = c.r_lut[(luma + c.r_hi) & kWrapModMask];
    const u32 g = c.g_lut[(luma + c.g_hi) & kWrapModMask];
    const u32 b = c.b_lut[(luma + c.b_hi) & kWrapModMask];
    return r | (g << 8u) | (b << 16u) | kOpaqueAlphaU32;
}

template <usize kChannels> void WritePixelLut(byte* dst, i32 luma, const ChromaParams& c) noexcept {
    StoreRgb<kChannels>(dst, c.r_lut[(luma + c.r_hi) & kWrapModMask], c.g_lut[(luma + c.g_hi) & kWrapModMask],
                        c.b_lut[(luma + c.b_hi) & kWrapModMask]);
}

template <usize kChannels> void WritePixelPairLut(byte* dst, i32 luma0, i32 luma1, const ChromaParams& c) noexcept {
    if constexpr (kChannels == kRgbaChannels) {
        const u64 pair = u64{PackRgbaLut(luma0, c)} | (u64{PackRgbaLut(luma1, c)} << 32u);
        std::memcpy(dst, &pair, sizeof(pair));
    } else {
        WritePixelLut<kChannels>(dst, luma0, c);
        WritePixelLut<kChannels>(dst + kChannels, luma1, c);
    }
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
    if (cr_dc && cb_dc) {
        if (y_dc) {
            WriteSubblockSolid<kChannels>(base, row_stride, y_val, cr_val, cb_val);
            return;
        }
        const ChromaParams c = MakeChromaParams(cr_val, cb_val);
        for (usize y = 0u; y < kBlockDim; ++y) {
            byte* row = base + y * row_stride;
            const usize y_row = y * kBlockDim;
            for (usize x = 0u; x < kBlockDim; x += 2u) {
                WritePixelPairLut<kChannels>(row + x * kChannels, y_blk[y_row + x], y_blk[y_row + x + 1u], c);
            }
        }
        return;
    }
    if (y_dc) {
        WriteSubblockFlatLuma<kChannels>(base, row_stride, cr, cb, cr_dc, cb_dc, cr_val, cb_val, chroma_offset, y_val);
        return;
    }
    for (usize qy = 0u; qy < kBlockDim / 2u; ++qy) {
        byte* row0 = base + qy * 2u * row_stride;
        byte* row1 = row0 + row_stride;
        const usize y_row0 = qy * 2u * kBlockDim;
        const usize y_row1 = y_row0 + kBlockDim;
        const usize c_row = chroma_offset + qy * kBlockDim;
        for (usize qx = 0u; qx < kBlockDim / 2u; ++qx) {
            const ChromaParams c = MakeChromaParams(cr_dc ? cr_val : cr[c_row + qx], cb_dc ? cb_val : cb[c_row + qx]);
            const usize x0 = qx * 2u;
            WritePixelPairLut<kChannels>(row0, y_blk[y_row0 + x0], y_blk[y_row0 + x0 + 1u], c);
            WritePixelPairLut<kChannels>(row1, y_blk[y_row1 + x0], y_blk[y_row1 + x0 + 1u], c);
            row0 += kChannels * 2u;
            row1 += kChannels * 2u;
        }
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
                                 mb.y_blk[0], (mb.dc_mask & 4u) != 0u, mb.y_dc[0]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * kChannels, row_stride, mb.cr, mb.cb, cr_is_dc, cb_is_dc,
                                 mb.cr_dc, mb.cb_dc, 4u, mb.y_blk[1], (mb.dc_mask & 8u) != 0u, mb.y_dc[1]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * row_stride, row_stride, mb.cr, mb.cb, cr_is_dc, cb_is_dc,
                                 mb.cr_dc, mb.cb_dc, 32u, mb.y_blk[2], (mb.dc_mask & 16u) != 0u, mb.y_dc[2]);
        WriteSubblock<kChannels>(mb_base + kBlockDim * row_stride + kBlockDim * kChannels, row_stride, mb.cr, mb.cb,
                                 cr_is_dc, cb_is_dc, mb.cr_dc, mb.cb_dc, 36u, mb.y_blk[3], (mb.dc_mask & 32u) != 0u,
                                 mb.y_dc[3]);
        return;
    }
    if (cr_is_dc) mb.cr.fill(mb.cr_dc);
    if (cb_is_dc) mb.cb.fill(mb.cb_dc);
    for (usize i = 0u; i < kLumaBlocksPerMb; ++i) {
        if ((mb.dc_mask & static_cast<u8>(4u << i)) != 0u) mb.y_blk[i].fill(mb.y_dc[i]);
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

    MacroblockState mb{};
    i32 dc_cr = 0;
    i32 dc_cb = 0;
    i32 dc_y = 0;

    // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
    for (u32 mx = 0u; mx < mb_w; ++mx) {
        for (u32 my = 0u; my < mb_h; ++my) {
            mb.dc_mask = 0u;
            const auto cr_dc = DecodeBlock(bits, qscale, version, false, dc_cr, mb.cr_dc, mb.cr);
            if (!cr_dc) return std::unexpected(cr_dc.error());
            if (*cr_dc) mb.dc_mask |= 1u;
            const auto cb_dc = DecodeBlock(bits, qscale, version, false, dc_cb, mb.cb_dc, mb.cb);
            if (!cb_dc) return std::unexpected(cb_dc.error());
            if (*cb_dc) mb.dc_mask |= 2u;
            for (usize i = 0u; i < kLumaBlocksPerMb; ++i) {
                const auto y_dc = DecodeBlock(bits, qscale, version, true, dc_y, mb.y_dc[i], mb.y_blk[i]);
                if (!y_dc) return std::unexpected(y_dc.error());
                if (*y_dc) mb.dc_mask |= static_cast<u8>(4u << i);
            }
            WriteMacroblock<kChannels>(output, width, height, mx * static_cast<u32>(kMacroblockDim),
                                       my * static_cast<u32>(kMacroblockDim), mb);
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
