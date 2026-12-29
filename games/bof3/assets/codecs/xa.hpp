#pragma once

#include <engine/core/types.hpp>

#include <array>
#include <expected>
#include <span>
#include <string_view>

namespace bof3::assets::codecs::xa {

inline constexpr ::core::usize kSectorBytes = 2336u;
inline constexpr ::core::usize kSubheaderBytes = 8u;
inline constexpr ::core::usize kSoundGroupsPerSector = 18u;
inline constexpr ::core::usize kSoundGroupBytes = 128u;
inline constexpr ::core::usize kBlocksPerGroup = 8u;
inline constexpr ::core::usize kBlocksPerGroup8Bit = 4u;
inline constexpr ::core::usize kSamplesPerBlock = 28u;
inline constexpr ::core::usize kMaxSectorSamples = kSoundGroupsPerSector * kBlocksPerGroup * kSamplesPerBlock;
inline constexpr ::core::usize kMaxSectorSamples8Bit = kSoundGroupsPerSector * kBlocksPerGroup8Bit * kSamplesPerBlock;
inline constexpr ::core::u32 kFullSampleRateHz = 37800u;
inline constexpr ::core::u32 kHalfSampleRateHz = 18900u;

inline constexpr ::core::u8 kSubmodeVideoFlag = 0x02u;
inline constexpr ::core::u8 kSubmodeAudioFlag = 0x04u;
inline constexpr ::core::u8 kSubmodeDataFlag = 0x08u;
inline constexpr ::core::u8 kSubmodeForm2Flag = 0x20u;
inline constexpr ::core::u8 kCodingStereoFlag = 0x01u;
inline constexpr ::core::u8 kCodingHalfRateFlag = 0x04u;
inline constexpr ::core::u8 kCoding8BitFlag = 0x10u;

struct Header {
    ::core::u8 file = 0u;
    ::core::u8 channel = 0u;
    ::core::u8 submode = 0u;
    ::core::u8 coding = 0u;

    [[nodiscard]] constexpr bool IsVideo() const noexcept { return (submode & kSubmodeVideoFlag) != 0u; }
    [[nodiscard]] constexpr bool IsAudio() const noexcept { return (submode & kSubmodeAudioFlag) != 0u; }
    [[nodiscard]] constexpr bool IsStereo() const noexcept { return (coding & kCodingStereoFlag) != 0u; }
    [[nodiscard]] constexpr bool Is8Bit() const noexcept { return (coding & kCoding8BitFlag) != 0u; }
    [[nodiscard]] constexpr ::core::u32 SampleRateHz() const noexcept {
        return (coding & kCodingHalfRateFlag) != 0u ? kHalfSampleRateHz : kFullSampleRateHz;
    }
};

struct PredictorState {
    std::array<::core::i32, 2> prev1{};
    std::array<::core::i32, 2> prev2{};
};

// Parses and validates the duplicated 8-byte CD-ROM XA subheader at the start of a 2336-byte sector.
[[nodiscard]] std::expected<Header, std::string_view> ParseHeader(::core::ByteSpan sector) noexcept;

// Decodes one 2336-byte 4-bit or 8-bit XA ADPCM audio sector into caller-supplied out_pcm.
// For 4-bit sectors, out_pcm receives 4032 i16 samples (2016 stereo L/R frames or 4032 mono samples).
// For 8-bit sectors, out_pcm receives 2016 i16 samples (1008 stereo L/R frames or 2016 mono samples).
// Returns the total number of i16 samples written. Zero heap allocations.
[[nodiscard]] std::expected<::core::usize, std::string_view>
DecodeSector(::core::ByteSpan sector, PredictorState& state, std::span<::core::i16> out_pcm) noexcept;

} // namespace bof3::assets::codecs::xa
