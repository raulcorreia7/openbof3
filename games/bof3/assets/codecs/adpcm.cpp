#include <bof3/assets/codecs/adpcm.hpp>

#include <algorithm>
#include <array>

namespace bof3::assets::codecs::adpcm {
namespace {

using core::i16;
using core::i32;
using core::u16;
using core::u32;
using core::u8;
using core::usize;

constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;
constexpr usize kDataBytes = 14u;
constexpr u8 kNibbleMask = 0x0Fu;
constexpr u32 kNibbleBits = 4u;
constexpr usize kNibbleValues = 16u;
constexpr usize kShiftValues = 13u;
constexpr u32 kSampleShift = 12u;
constexpr u8 kMaxShift = 12u;
constexpr u8 kReservedShift = 9u;
constexpr u8 kMaxFilter = 4u;
constexpr i32 kPredictorShift = 6;

constexpr std::array<i32, 5> kPosCoeff = {0, 60, 115, 98, 122};
constexpr std::array<i32, 5> kNegCoeff = {0, 0, -52, -55, -60};

consteval std::array<std::array<i32, kNibbleValues>, kShiftValues> BuildNibbleScaleTable() {
    std::array<std::array<i32, kNibbleValues>, kShiftValues> table{};
    for (usize shift = 0u; shift < kShiftValues; ++shift) {
        for (usize nibble = 0u; nibble < kNibbleValues; ++nibble) {
            const auto signed_top = static_cast<i32>(static_cast<i16>(static_cast<u16>(nibble) << kSampleShift));
            table[shift][nibble] = signed_top >> shift;
        }
    }
    return table;
}

alignas(64) constexpr auto kNibbleScale = BuildNibbleScaleTable();

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return static_cast<i16>(std::clamp(value, kI16Min, kI16Max));
}

} // namespace

void DecodeBlock(core::ByteSpan block_16b, PredictorState& state, std::span<i16, kBlockSamples> out_pcm) noexcept {
    if (block_16b.size() < kBlockBytes) {
        std::ranges::fill(out_pcm, i16{0});
        return;
    }

    const u8 header = std::to_integer<u8>(block_16b[0]);
    const u8 raw_shift = header & kNibbleMask;
    const usize shift = raw_shift > kMaxShift ? kReservedShift : raw_shift;
    const u8 raw_filter = static_cast<u8>(header >> kNibbleBits);
    const usize filter = raw_filter > kMaxFilter ? 0u : raw_filter;

    const auto* data = reinterpret_cast<const u8*>(block_16b.data()) + 2u;
    const i32* lut = kNibbleScale[shift].data();
    i16* out = out_pcm.data();

    if (filter == 0u) {
        for (usize i = 0u; i < kDataBytes; ++i) {
            const u8 packed = data[i];
            out[i * 2u] = static_cast<i16>(lut[packed & kNibbleMask]);
            out[i * 2u + 1u] = static_cast<i16>(lut[packed >> kNibbleBits]);
        }
        state.prev2 = out[kBlockSamples - 2u];
        state.prev1 = out[kBlockSamples - 1u];
        return;
    }

    const i32 f0 = kPosCoeff[filter];
    const i32 f1 = kNegCoeff[filter];
    i32 p1 = state.prev1;
    i32 p2 = state.prev2;

    for (usize i = 0u; i < kDataBytes; ++i) {
        const u8 packed = data[i];
        const i32 base0 = lut[packed & kNibbleMask] + ((p2 * f1) >> kPredictorShift);
        const i32 base1 = lut[packed >> kNibbleBits] + ((p1 * f1) >> kPredictorShift);
        const i16 s0 = Clamp16(base0 + ((p1 * f0) >> kPredictorShift));
        const i16 s1 = Clamp16(base1 + ((static_cast<i32>(s0) * f0) >> kPredictorShift));
        out[i * 2u] = s0;
        out[i * 2u + 1u] = s1;
        p2 = s0;
        p1 = s1;
    }

    state.prev1 = static_cast<i16>(p1);
    state.prev2 = static_cast<i16>(p2);
}

} // namespace bof3::assets::codecs::adpcm
