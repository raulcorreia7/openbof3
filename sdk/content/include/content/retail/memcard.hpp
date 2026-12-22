#pragma once

#include <foundation/base/scalars.hpp>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

inline constexpr usize memcard_size = 128U * 1024U;
inline constexpr usize memcard_frame_size = 128U;
inline constexpr usize memcard_block_size = 8192U;
inline constexpr usize memcard_slot_count = 15U;
inline constexpr usize memcard_slot_name_bytes = 20U;
inline constexpr u16 memcard_next_block_end = 0xFFFFU;
inline constexpr u32 memcard_state_in_use_first = 0x51U;
inline constexpr u32 memcard_state_free = 0xA0U;

struct MemCardSlotInfo {
    u32 state = memcard_state_free;
    u32 size = 0;
    u16 next_block = memcard_next_block_end;
    bool occupied = false;
    std::string filename;
};

struct MemCardSlot {
    MemCardSlotInfo info;
    std::array<std::byte, memcard_block_size> data{};
};

// Computes the PS1 XOR checksum over the first 127 bytes of a 128-byte frame.
u8 memcard_frame_checksum(std::span<const std::byte, memcard_frame_size> frame) noexcept;

// Validates card size, 'MC' magic, frame checksums (frames 0..63), directory states,
// and the frame-63 test-sector mirror of frame 0.
bool validate_memcard(std::span<const std::byte> card) noexcept;

// Formats a 128 KiB buffer as a blank PS1 memory card image.
void format_blank_memcard(std::span<std::byte, memcard_size> card) noexcept;
std::vector<std::byte> make_blank_memcard();

// Reads directory metadata for a 1-based slot [1..15].
// Throws std::invalid_argument/std::out_of_range on bad size or slot, std::runtime_error on bad checksum.
MemCardSlotInfo read_memcard_slot_info(std::span<const std::byte> card, u32 slot);

// Reads directory metadata and raw 8 KiB block data for a 1-based slot [1..15].
// Throws std::invalid_argument/std::out_of_range on bad size or slot, std::runtime_error on bad checksum.
MemCardSlot read_memcard_slot(std::span<const std::byte> card, u32 slot);

// Writes a single-block directory entry and 8 KiB payload to a 1-based slot [1..15].
// If data is empty, the 8 KiB slot block is zero-filled; otherwise data.size() must equal memcard_block_size.
// Throws on invalid card size, slot, filename, data size, or non-single-block occupied slot.
void write_memcard_slot(std::span<std::byte> card, u32 slot, std::string_view filename,
                        std::span<const std::byte> data = {});

} // namespace content::retail
