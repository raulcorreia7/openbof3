#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace content::retail {

struct VabProgram {
    std::uint8_t tones, volume, priority, mode, pan;
    std::array<std::byte, 11> attributes;
};

struct VabTone {
    std::uint8_t priority, mode, volume, pan, center, shift, low, high;
    std::array<std::byte, 8> modulation;
    std::uint16_t adsr1, adsr2, program, sample;
    std::array<std::byte, 8> reserved;
};

struct VabHeader {
    const std::uint32_t id, bank_bytes;
    const std::uint16_t reserved, tone_count, sample_count;
    const std::uint8_t volume, pan;
    const std::array<std::byte, 6> attributes;
    const std::array<VabProgram, 128> programs;
    // One block for each nonempty program in index order.
    const std::vector<std::array<VabTone, 16>> blocks;
    // One-based, in units of eight bytes. Retail tone references can be out of range.
    const std::array<std::uint16_t, 256> sample_sizes;
};

struct AdpcmFrame {
    std::uint8_t filter_shift, flags;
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
