#pragma once

#include <engine/core/types.hpp>

#include <span>

namespace bof3::assets::codecs::adpcm {

inline constexpr core::usize kBlockBytes = 16u;
inline constexpr core::usize kBlockSamples = 28u;
inline constexpr core::u8 kFlagLoopEnd = 0x01u;
inline constexpr core::u8 kFlagRepeat = 0x02u;
inline constexpr core::u8 kFlagLoopStart = 0x04u;

struct PredictorState {
    core::i16 prev1 = 0;
    core::i16 prev2 = 0;
};

// Bit-exact PS1 SPU ADPCM 16-byte block decoder (filter > 4 -> 0, shift > 12 -> 9).
// Zero heap allocations; writes exactly 28 signed 16-bit PCM samples into out_pcm.
void DecodeBlock(core::ByteSpan block_16b, PredictorState& state, std::span<core::i16, kBlockSamples> out_pcm) noexcept;

} // namespace bof3::assets::codecs::adpcm
