#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr usize kVabProgramAttributeBytes = 11;
inline constexpr usize kVabToneModulationBytes = 8;
inline constexpr usize kVabToneReservedBytes = 8;
inline constexpr usize kVabAdpcmNibbleBytes = 14;

struct VabProgram {
    u8 tones, volume, priority, mode, pan;
    std::array<std::byte, kVabProgramAttributeBytes> attributes;
};

struct VabTone {
    u8 priority, mode, volume, pan, center, shift, low, high;
    std::array<std::byte, kVabToneModulationBytes> modulation;
    u16 adsr1, adsr2, program, sample;
    std::array<std::byte, kVabToneReservedBytes> reserved;
};

struct VabHeader {
    const u32 id, bank_bytes;
    const u16 reserved, tone_count, sample_count;
    const u8 volume, pan;
    const std::array<std::byte, 6> attributes;
    const std::array<VabProgram, 128> programs;
    // One block for each nonempty program in index order.
    const std::vector<std::array<VabTone, 16>> blocks;
    // One-based, in units of eight bytes. Retail tone references can be out of range.
    const std::array<u16, 256> sample_sizes;
};

struct AdpcmFrame {
    u8 filter_shift, flags;
    std::array<std::byte, kVabAdpcmNibbleBytes> nibbles;
};

struct VabBody {
    const std::vector<AdpcmFrame> frames;
};

VabHeader ParseVabHeader(std::span<const std::byte> bytes);
VabBody ParseVabBody(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeVabHeader(const VabHeader& header);
std::vector<std::byte> EncodeVabBody(const VabBody& body);
void ValidateVabBodyBytes(std::span<const std::byte> bytes);
void ValidateBank(const VabHeader& header, const VabBody& body);
void ValidateBank(const VabHeader& header, std::span<const std::byte> body_bytes);

} // namespace bof3::assets::formats
