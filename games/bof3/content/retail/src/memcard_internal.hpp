#pragma once

#include <bof3/content/retail/memcard.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string_view>

namespace bof3::retail::memcard_detail {

inline constexpr u32 block_state_mask = 0xF0U;
inline constexpr u32 block_state_in_use_mask = 0x50U;
inline constexpr u32 broken_sector_word = 0xFFFFFFFFU;
inline constexpr usize broken_sector_frame_begin = 16U;
inline constexpr usize broken_sector_frame_end = 36U;
inline constexpr usize test_sector_frame = 63U;
inline constexpr usize checked_frame_count = 64U;
inline constexpr usize dir_size_offset = 4U;
inline constexpr usize dir_next_offset = 8U;
inline constexpr usize dir_name_offset = 0x0AU;
inline constexpr usize frame_checksum_offset = memcard_frame_size - 1U;

inline u8 compute_frame_checksum(const std::byte* frame) noexcept {
    u8 checksum = 0U;
    for (usize i = 0; i < frame_checksum_offset; ++i) {
        checksum = static_cast<u8>(checksum ^ std::to_integer<u8>(frame[i]));
    }
    return checksum;
}

inline void update_frame_checksum(std::byte* frame) noexcept {
    frame[frame_checksum_offset] = std::byte{compute_frame_checksum(frame)};
}

inline bool frame_checksum_valid(std::span<const std::byte> card, usize frame_index) noexcept {
    const std::byte* frame = card.data() + (frame_index * memcard_frame_size);
    return std::to_integer<u8>(frame[frame_checksum_offset]) == compute_frame_checksum(frame);
}

inline bool valid_directory_state(u32 state) noexcept {
    const u32 masked = state & block_state_mask;
    return masked == block_state_in_use_mask || masked == memcard_state_free;
}

inline void write_le16(std::byte* dst, u16 value) noexcept {
    dst[0] = static_cast<std::byte>(value & 0xFFU);
    dst[1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
}

inline void write_le32(std::byte* dst, u32 value) noexcept {
    for (u32 i = 0; i < 4U; ++i) {
        dst[i] = static_cast<std::byte>((value >> (i * 8U)) & 0xFFU);
    }
}

inline void write_dir_frame(std::byte* frame, u32 state, u32 size, u16 next, std::string_view name) noexcept {
    std::memset(frame, 0, memcard_frame_size);
    write_le32(frame, state);
    write_le32(frame + dir_size_offset, size);
    write_le16(frame + dir_next_offset, next);
    const usize copy_size = std::min(name.size(), memcard_slot_name_bytes);
    if (copy_size > 0U) {
        std::memcpy(frame + dir_name_offset, name.data(), copy_size);
    }
    update_frame_checksum(frame);
}

inline void check_card_and_slot(usize card_bytes, u32 slot) {
    if (card_bytes != memcard_size) {
        throw std::invalid_argument("memory card image must be 131072 bytes");
    }
    if (slot < 1U || slot > static_cast<u32>(memcard_slot_count)) {
        throw std::out_of_range("memory card slot must be in range 1..15");
    }
}

inline MemCardSlotInfo parse_slot_frame(std::span<const std::byte> card, u32 slot) {
    check_card_and_slot(card.size(), slot);
    const auto frame_index = static_cast<usize>(slot);
    if (!frame_checksum_valid(card, frame_index)) {
        throw std::runtime_error("memory card directory frame checksum mismatch");
    }
    const auto frame = card.subspan(frame_index * memcard_frame_size, memcard_frame_size);
    MemCardSlotInfo info;
    info.state = wire::read32(frame, 0U);
    info.size = wire::read32(frame, dir_size_offset);
    info.next_block = wire::read16(frame, dir_next_offset);
    info.occupied = info.state == memcard_state_in_use_first;

    const auto* name_ptr = reinterpret_cast<const char*>(frame.data() + dir_name_offset);
    const void* end = std::memchr(name_ptr, '\0', memcard_slot_name_bytes);
    const usize length =
        end != nullptr ? static_cast<usize>(static_cast<const char*>(end) - name_ptr) : memcard_slot_name_bytes;
    info.filename.assign(name_ptr, length);
    return info;
}

inline bool is_slot_free_or_deleted(std::span<const std::byte> card, u32 slot) {
    const MemCardSlotInfo info = parse_slot_frame(card, slot);
    return (info.state & block_state_mask) == memcard_state_free;
}

} // namespace bof3::retail::memcard_detail
