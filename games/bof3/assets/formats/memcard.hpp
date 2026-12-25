#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3::assets::formats {

using ::core::byte;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr usize kMemcardSize = 128U * 1024U;
inline constexpr usize kMemcardFrameSize = 128U;
inline constexpr usize kMemcardBlockSize = 8192U;
inline constexpr usize kMemcardSlotCount = 15U;
inline constexpr usize kMemcardSlotNameBytes = 20U;
inline constexpr usize kMemcardMaxSaveBytes = kMemcardSlotCount * kMemcardBlockSize;
inline constexpr u16 kMemcardNextBlockEnd = 0xFFFFU;
inline constexpr u32 kMemcardStateInUseFirst = 0x51U;
inline constexpr u32 kMemcardStateInUseMid = 0x52U;
inline constexpr u32 kMemcardStateInUseLast = 0x53U;
inline constexpr u32 kMemcardStateFree = 0xA0U;
inline constexpr u32 kMemcardStateDeletedFirst = 0xA1U;
inline constexpr u32 kMemcardStateDeletedMid = 0xA2U;
inline constexpr u32 kMemcardStateDeletedLast = 0xA3U;

enum class MemCardImageFormat : u8 {
    Unknown,
    Mcr,
    Mcd,
    Srm,
};

struct MemCardSlotInfo {
    u32 state = kMemcardStateFree;
    u32 size = 0;
    u16 next_block = kMemcardNextBlockEnd;
    bool occupied = false;
    std::string filename;
};

struct MemCardSlot {
    MemCardSlotInfo info;
    std::array<std::byte, kMemcardBlockSize> data{};
};

struct MemCardSaveEntry {
    u32 first_slot = 0;
    std::string filename;
    u32 declared_size = 0;
    std::vector<u32> blocks;
    std::vector<std::byte> data;
};

// Detects emulator memory card image extension (.mcr, .mcd, .srm), case-insensitively.
[[nodiscard]] MemCardImageFormat DetectMemcardImageFormat(std::string_view path_or_ext) noexcept;

// Computes the PS1 XOR checksum over the first 127 bytes of a 128-byte frame.
u8 MemcardFrameChecksum(std::span<const std::byte, kMemcardFrameSize> frame) noexcept;

// Validates card size, 'MC' magic, frame checksums (frames 0..63), directory states,
// and the frame-63 test-sector mirror of frame 0.
bool ValidateMemcard(std::span<const std::byte> card) noexcept;

// Formats a 128 KiB buffer as a blank PS1 memory card image.
void FormatBlankMemcard(std::span<std::byte, kMemcardSize> card) noexcept;
std::vector<std::byte> MakeBlankMemcard();

// Reads directory metadata for a 1-based slot [1..15].
// Throws std::invalid_argument/std::out_of_range on bad size or slot, std::runtime_error on bad checksum.
MemCardSlotInfo ReadMemcardSlotInfo(std::span<const std::byte> card, u32 slot);

// Reads directory metadata and raw 8 KiB block data for a 1-based slot [1..15].
// Throws std::invalid_argument/std::out_of_range on bad size or slot, std::runtime_error on bad checksum.
MemCardSlot ReadMemcardSlot(std::span<const std::byte> card, u32 slot);

// Writes a single-block directory entry and 8 KiB payload to a 1-based slot [1..15].
// If data is empty, the 8 KiB slot block is zero-filled; otherwise data.size() must equal memcard_block_size.
// Throws on invalid card size, slot, filename, data size, or non-single-block occupied slot.
void WriteMemcardSlot(std::span<std::byte> card, u32 slot, std::string_view filename,
                      std::span<const std::byte> data = {});

// Lists all occupied single-block and multi-block saves on a 128 KiB card.
[[nodiscard]] std::vector<MemCardSaveEntry> ListMemcardSaves(std::span<const std::byte> card);

// Reads the full concatenated block chain starting at a 1-based head slot [1..15].
// Throws on bad card size, bad slot, bad checksum, non-head slot, or corrupted/cyclic chain.
[[nodiscard]] MemCardSaveEntry ReadMemcardSave(std::span<const std::byte> card, u32 first_slot);

// Writes a 1..15-block save (0..122880 bytes, zero-padded to an 8 KiB boundary).
// Reuses free/deleted blocks and honors preferred_first_slot when non-zero and available.
// Returns the assigned 1-based head slot.
u32 WriteMemcardSave(std::span<std::byte> card, std::string_view filename, std::span<const std::byte> data,
                     u32 preferred_first_slot = 0U);

// Frees every block in the save chain starting at a 1-based head slot [1..15].
void DeleteMemcardSave(std::span<std::byte> card, u32 first_slot);

} // namespace bof3::assets::formats
