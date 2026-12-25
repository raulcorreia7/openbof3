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
constexpr u32 kSampleShift = 12u;
constexpr i32 kMaxShift = 12;
constexpr i32 kReservedShift = 9;
constexpr i32 kMaxFilter = 4;
constexpr i32 kPredictorShift = 6;

constexpr std::array<i32, 5> kPosCoeff = {0, 60, 115, 98, 122};
constexpr std::array<i32, 5> kNegCoeff = {0, 0, -52, -55, -60};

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
    i32 shift = static_cast<i32>(header & kNibbleMask);
    if (shift > kMaxShift) shift = kReservedShift;
    i32 filter = static_cast<i32>((header >> kNibbleBits) & kNibbleMask);
    if (filter > kMaxFilter) filter = 0;

    const i32 f0 = kPosCoeff[static_cast<usize>(filter)];
    const i32 f1 = kNegCoeff[static_cast<usize>(filter)];
    i32 p1 = state.prev1;
    i32 p2 = state.prev2;

    for (usize i = 0u; i < kDataBytes; ++i) {
        const u8 packed = std::to_integer<u8>(block_16b[2u + i]);
        const auto lo = static_cast<u16>(packed & kNibbleMask);
        const i32 scaled0 = static_cast<i32>(static_cast<i16>(lo << kSampleShift)) >> shift;
        const i32 pred0 = ((p1 * f0) >> kPredictorShift) + ((p2 * f1) >> kPredictorShift);
        const i16 s0 = Clamp16(scaled0 + pred0);
        out_pcm[i * 2u] = s0;
        p2 = p1;
        p1 = s0;

        const auto hi = static_cast<u16>(packed >> kNibbleBits);
        const i32 scaled1 = static_cast<i32>(static_cast<i16>(hi << kSampleShift)) >> shift;
        const i32 pred1 = ((p1 * f0) >> kPredictorShift) + ((p2 * f1) >> kPredictorShift);
        const i16 s1 = Clamp16(scaled1 + pred1);
        out_pcm[i * 2u + 1u] = s1;
        p2 = p1;
        p1 = s1;
    }

    state.prev1 = static_cast<i16>(p1);
    state.prev2 = static_cast<i16>(p2);
}

} // namespace bof3::assets::codecs::adpcm
