#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct VabProgram {
    u8 tones, volume, priority, mode, pan;
    std::array<std::byte, 11> attributes;
};

struct VabTone {
    u8 priority, mode, volume, pan, center, shift, low, high;
    std::array<std::byte, 8> modulation;
    u16 adsr1, adsr2, program, sample;
    std::array<std::byte, 8> reserved;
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
    std::array<std::byte, 14> nibbles;
};

struct VabBody {
    const std::vector<AdpcmFrame> frames;
};

VabHeader parse_vab_header(std::span<const std::byte> bytes);
VabBody parse_vab_body(std::span<const std::byte> bytes);
std::vector<std::byte> encode_vab_header(const VabHeader& header);
std::vector<std::byte> encode_vab_body(const VabBody& body);
void validate_bank(const VabHeader& header, const VabBody& body);

} // namespace content::retail
