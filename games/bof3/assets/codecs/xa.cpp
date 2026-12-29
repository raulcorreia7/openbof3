#include <bof3/assets/codecs/xa.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::assets::codecs::xa {
namespace {

using core::i16;
using core::i32;
using core::u16;
using core::u32;
using core::u8;
using core::usize;

constexpr usize kSubheaderCopyOffset = 4u;
constexpr usize kSubheaderCodingOffset = 3u;
constexpr usize kHeaderOffset = 4u;
constexpr usize kPayloadOffset = 16u;
constexpr usize kRowStride = 4u;
constexpr u8 kNibbleMask = 0x0Fu;
constexpr u8 kFilterMask = 0x03u;
constexpr u32 kNibbleBits = 4u;
constexpr u32 kSampleShift = 12u;
constexpr u32 kSampleShift8Bit = 8u;
constexpr i32 kMaxShift = 12;
constexpr i32 kMaxShift8Bit = 8;
constexpr i32 kReservedShift = 9;
constexpr i32 kRoundBias = 32;
constexpr i32 kPredictorShift = 6;
constexpr i32 kI16Min = -32768;
constexpr i32 kI16Max = 32767;

constexpr std::array<i32, 4> kPosCoeff = {0, 60, 115, 98};
constexpr std::array<i32, 4> kNegCoeff = {0, 0, -52, -55};

[[nodiscard]] constexpr i16 Clamp16(i32 value) noexcept {
    return static_cast<i16>(std::clamp(value, kI16Min, kI16Max));
}

void DecodeUnit4Bit(core::ByteSpan group, usize unit, usize channel, PredictorState& state,
                    std::span<i16, kSamplesPerBlock> out) noexcept {
    const u8 hdr = std::to_integer<u8>(group[kHeaderOffset + unit]);
    i32 shift = static_cast<i32>(hdr & kNibbleMask);
    if (shift > kMaxShift) shift = kReservedShift;
    const auto filter = static_cast<usize>((hdr >> kNibbleBits) & kFilterMask);
    const i32 f0 = kPosCoeff[filter];
    const i32 f1 = kNegCoeff[filter];

    i32 p1 = state.prev1[channel];
    i32 p2 = state.prev2[channel];
    const usize byte_col = unit >> 1u;
    const bool high_nibble = (unit & 1u) != 0u;

    for (usize s = 0u; s < kSamplesPerBlock; ++s) {
        const u8 packed = std::to_integer<u8>(group[kPayloadOffset + s * kRowStride + byte_col]);
        const u16 nib = high_nibble ? static_cast<u16>(packed >> kNibbleBits) : static_cast<u16>(packed & kNibbleMask);
        const i32 scaled = static_cast<i32>(static_cast<i16>(nib << kSampleShift)) >> shift;
        const i32 pred = (p1 * f0 + p2 * f1 + kRoundBias) >> kPredictorShift;
        const i16 val = Clamp16(scaled + pred);
        out[s] = val;
        p2 = p1;
        p1 = val;
    }

    state.prev1[channel] = p1;
    state.prev2[channel] = p2;
}

void DecodeUnit8Bit(core::ByteSpan group, usize unit, usize channel, PredictorState& state,
                    std::span<i16, kSamplesPerBlock> out) noexcept {
    const u8 hdr = std::to_integer<u8>(group[kHeaderOffset + unit]);
    const i32 shift = std::min(static_cast<i32>(hdr & kNibbleMask), kMaxShift8Bit);
    const auto filter = static_cast<usize>((hdr >> kNibbleBits) & kFilterMask);
    const i32 f0 = kPosCoeff[filter];
    const i32 f1 = kNegCoeff[filter];

    i32 p1 = state.prev1[channel];
    i32 p2 = state.prev2[channel];

    for (usize s = 0u; s < kSamplesPerBlock; ++s) {
        const u8 packed = std::to_integer<u8>(group[kPayloadOffset + s * kRowStride + unit]);
        const i32 scaled = static_cast<i32>(static_cast<i16>(static_cast<u16>(packed) << kSampleShift8Bit)) >> shift;
        const i32 pred = (p1 * f0 + p2 * f1 + kRoundBias) >> kPredictorShift;
        const i16 val = Clamp16(scaled + pred);
        out[s] = val;
        p2 = p1;
        p1 = val;
    }

    state.prev1[channel] = p1;
    state.prev2[channel] = p2;
}

} // namespace

std::expected<Header, std::string_view> ParseHeader(core::ByteSpan sector) noexcept {
    if (sector.size() < kSubheaderBytes) return std::unexpected("truncated XA subheader");
    if (std::memcmp(sector.data(), sector.data() + kSubheaderCopyOffset, kSubheaderCopyOffset) != 0) {
        return std::unexpected("XA subheader mismatch");
    }
    return Header{
        std::to_integer<u8>(sector[0]),
        std::to_integer<u8>(sector[1]),
        std::to_integer<u8>(sector[2]),
        std::to_integer<u8>(sector[kSubheaderCodingOffset]),
    };
}

std::expected<usize, std::string_view> DecodeSector(core::ByteSpan sector, PredictorState& state,
                                                    std::span<i16> out_pcm) noexcept {
    if (sector.size() < kSectorBytes) return std::unexpected("truncated XA sector");
    const auto header = ParseHeader(sector);
    if (!header) return std::unexpected(header.error());
    if (!header->IsAudio()) return std::unexpected("XA sector is not audio");
    const bool is_8bit = header->Is8Bit();
    const usize required_samples = is_8bit ? kMaxSectorSamples8Bit : kMaxSectorSamples;
    if (out_pcm.size() < required_samples) return std::unexpected("XA output buffer too small");

    const bool stereo = header->IsStereo();
    const core::ByteSpan payload = sector.subspan(kSubheaderBytes);
    usize write_pos = 0u;
    std::array<i16, kSamplesPerBlock> left_buf{};
    std::array<i16, kSamplesPerBlock> right_buf{};

    for (usize g = 0u; g < kSoundGroupsPerSector; ++g) {
        const core::ByteSpan group = payload.subspan(g * kSoundGroupBytes, kSoundGroupBytes);
        if (is_8bit) {
            if (stereo) {
                for (usize u = 0u; u < kBlocksPerGroup8Bit; u += 2u) {
                    DecodeUnit8Bit(group, u, 0u, state, left_buf);
                    DecodeUnit8Bit(group, u + 1u, 1u, state, right_buf);
                    for (usize s = 0u; s < kSamplesPerBlock; ++s) {
                        out_pcm[write_pos++] = left_buf[s];
                        out_pcm[write_pos++] = right_buf[s];
                    }
                }
            } else {
                for (usize u = 0u; u < kBlocksPerGroup8Bit; ++u) {
                    DecodeUnit8Bit(group, u, 0u, state, left_buf);
                    for (usize s = 0u; s < kSamplesPerBlock; ++s) {
                        out_pcm[write_pos++] = left_buf[s];
                    }
                }
            }
        } else if (stereo) {
            for (usize u = 0u; u < kBlocksPerGroup; u += 2u) {
                DecodeUnit4Bit(group, u, 0u, state, left_buf);
                DecodeUnit4Bit(group, u + 1u, 1u, state, right_buf);
                for (usize s = 0u; s < kSamplesPerBlock; ++s) {
                    out_pcm[write_pos++] = left_buf[s];
                    out_pcm[write_pos++] = right_buf[s];
                }
            }
        } else {
            for (usize u = 0u; u < kBlocksPerGroup; ++u) {
                DecodeUnit4Bit(group, u, 0u, state, left_buf);
                for (usize s = 0u; s < kSamplesPerBlock; ++s) {
                    out_pcm[write_pos++] = left_buf[s];
                }
            }
        }
    }
    return write_pos;
}

} // namespace bof3::assets::codecs::xa
