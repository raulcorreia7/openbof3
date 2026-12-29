#include "mdec_internal.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>

namespace bof3::assets::codecs::mdec::detail {
namespace {

using core::i16;
using core::i32;
using core::i8;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kBlockIndexMask = kBlockDim - 1u;
constexpr u32 kWordBits = BitReader::kWordBits;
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
constexpr u32 kEscapePrefixBits = 6u;
constexpr u32 kEscapePrefixCode = 1u;
constexpr u32 kEscapeTotalBits = 16u;
constexpr u32 kEobCode = 2u;
constexpr u32 kEobBits = 2u;
constexpr u32 kDcBits = 10u;
constexpr u32 kSignBit10 = 0x200u;
constexpr u32 kMask10 = 0x3FFu;
constexpr i32 kDcNullQscaleFactor = 4;
constexpr i32 kNegRoundOffset = 7;
constexpr i32 kPosRoundOffset = 4;
constexpr i32 kQuantShift = 3;
constexpr i32 kMaxDequant = 2047;
constexpr usize kDcTableSize = 9u;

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
constexpr std::array<DcVlc, kDcTableSize> kDcLumaTable = {{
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

constexpr std::array<DcVlc, kDcTableSize> kDcChromaTable = {{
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

constexpr auto kAcFastLut = BuildAcFastLut();
constexpr auto kAcLongLut = BuildAcLongLut();
constexpr auto kDcLumaLut = BuildDcLut(kDcLumaTable);
constexpr auto kDcChromaLut = BuildDcLut(kDcChromaTable);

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

[[nodiscard]] i32 SignExtend10(u32 v) noexcept {
    return (v & kSignBit10) != 0u ? static_cast<i32>(v | ~kMask10) : static_cast<i32>(v & kMask10);
}

[[nodiscard]] i16 DcOnlyPixel(i16 dc) noexcept {
    constexpr i32 kVScale = kBasis[0] >> kIdctVerticalShift;
    constexpr i32 kHScale = kBasis[0] >> kIdctHorizontalShift;
    const i32 v_out =
        WrapSigned(((i32{dc} * kVScale) >> kIdctProductShift) >> kIdctVerticalOutShift, kIdctVerticalBits);
    const i32 h_out = (v_out * kHScale) >> kIdctProductShift;
    return ClampIdctPixel(h_out);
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
        level = i32{i16{fast.level}};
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
    if (size == 0u || size >= kWordBits) return 0;
    const auto half = static_cast<i32>(1u << (size - 1u));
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

template <bool kQScaleZero> [[nodiscard]] i16 DequantizeDc(i32 level) noexcept {
    if constexpr (kQScaleZero) {
        return static_cast<i16>(level * kDcNullQscaleFactor);
    } else {
        const i32 magnitude = std::abs(level) * i32{kQuantTable[0]};
        const i32 odd = std::clamp(magnitude * 2 - 1, 0, kMaxDequant);
        return static_cast<i16>(level < 0 ? -odd : odd);
    }
}

template <bool kQScaleZero> [[nodiscard]] i16 DequantizeAcPrecomputed(i32 level, i32 scaled_q) noexcept {
    if constexpr (kQScaleZero) {
        return static_cast<i16>(level * kDcNullQscaleFactor);
    } else {
        const i32 mag = (std::abs(level) * scaled_q + (level < 0 ? kNegRoundOffset : kPosRoundOffset)) >> kQuantShift;
        const i32 odd = std::clamp(mag * 2 - 1, 0, kMaxDequant);
        return static_cast<i16>(level < 0 ? -odd : odd);
    }
}

} // namespace

void BitReader::Refill() noexcept {
    while (m_bits_left <= kWordBits * 2u && m_ptr + kWordPairBytes <= m_end) {
        u32 raw32 = 0u;
        std::memcpy(&raw32, m_ptr, sizeof(raw32));
        m_ptr += kWordPairBytes;
        u32 word32 = 0u;
        if constexpr (std::endian::native == std::endian::little) {
            word32 = std::rotl(raw32, static_cast<i32>(kWordBits));
        } else {
            const u32 w0 = std::byteswap(static_cast<u16>(raw32 >> kWordBits));
            const u32 w1 = std::byteswap(static_cast<u16>(raw32));
            word32 = (w0 << kWordBits) | w1;
        }
        m_buf |= u64{word32} << (kWordPairBits - m_bits_left);
        m_bits_left += kWordPairBits;
    }
    while (m_bits_left <= kRefillThresholdBits && m_ptr < m_end) {
        u16 w = 0u;
        std::memcpy(&w, m_ptr, sizeof(w));
        if constexpr (std::endian::native == std::endian::big) w = std::byteswap(w);
        m_ptr += 2u;
        m_buf |= u64{w} << (kRefillThresholdBits - m_bits_left);
        m_bits_left += kWordBits;
    }
}

template <bool kQScaleZero, bool kVersion3>
std::expected<bool, std::string_view> DecodeBlock(BitReader& bits, const i32* scaled_quant_zz, bool luma,
                                                  i32& dc_predictor, i16& dc_pixel, Block& output) noexcept {
    i16 dc_coeff = 0;
    if constexpr (kVersion3) {
        const auto delta = ReadDcDeltaV3(bits, luma);
        if (!delta) return std::unexpected(delta.error());
        dc_predictor += *delta;
        dc_coeff = DequantizeDc<kQScaleZero>(dc_predictor);
    } else {
        const auto dc = bits.Read(kDcBits);
        if (!dc) return std::unexpected("truncated MDEC code");
        dc_coeff = DequantizeDc<kQScaleZero>(SignExtend10(*dc));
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
        const usize pos = kQScaleZero ? idx : usize{kZigZag[idx]};
        const i16 dq = DequantizeAcPrecomputed<kQScaleZero>(level, kQScaleZero ? 0 : scaled_quant_zz[idx]);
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

template std::expected<bool, std::string_view> DecodeBlock<false, false>(BitReader&, const i32*, bool, i32&, i16&,
                                                                         Block&) noexcept;
template std::expected<bool, std::string_view> DecodeBlock<false, true>(BitReader&, const i32*, bool, i32&, i16&,
                                                                        Block&) noexcept;
template std::expected<bool, std::string_view> DecodeBlock<true, false>(BitReader&, const i32*, bool, i32&, i16&,
                                                                        Block&) noexcept;
template std::expected<bool, std::string_view> DecodeBlock<true, true>(BitReader&, const i32*, bool, i32&, i16&,
                                                                       Block&) noexcept;

} // namespace bof3::assets::codecs::mdec::detail
