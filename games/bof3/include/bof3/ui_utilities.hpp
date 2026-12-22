#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <span>

namespace bof3::ui {

// Shared text table constants matching retail decomp (include/game/text.h & hooks/mods.h).
inline constexpr u32 kTextVariableSlots = 16u;
inline constexpr u32 kTextVariableLength = 32u;
inline constexpr u32 kTextVariableMaxLength = kTextVariableLength - 1u;
inline constexpr std::size_t kTextFormatBufferWords = 8u;
inline constexpr std::size_t kTextFormatBufferBytes = kTextFormatBufferWords * sizeof(u32);
inline constexpr u8 kStringEnd = 0x00u;

// Shared message resource table address and Port_HookEvent metadata for UI_MessageGetText.
inline constexpr u32 kResourceTableBase = 0x8001A000u;
inline constexpr i32 kHookTextGet = 32;
inline constexpr i32 kHookTextShared = 1;

// Decoded result of looking up a shared message entry inside the resource table.
struct SharedMessageEntry {
    u8* text = nullptr;
    u32 group = 0;
    u32 index = 0;
};

// Clears the first eight 32-bit words (32 bytes) of the shared UI text format buffer.
inline void clear_format_buffer(std::span<u8, kTextFormatBufferBytes> buffer) noexcept {
    for (std::size_t i = 0; i < kTextFormatBufferBytes; ++i) {
        buffer[i] = 0u;
    }
}

// Copies up to 31 bytes of text into the 32-byte variable slot and NUL-terminates it.
// Uses a forward byte loop to preserve retail behavior for overlapping buffers.
inline void set_message_variable(u8* variables_base, u8 slot, u8 length, const u8* text) noexcept {
    const u8 clamped = length >= kTextVariableLength ? static_cast<u8>(kTextVariableMaxLength) : length;
    u8* dest = variables_base + (static_cast<std::size_t>(slot) * kTextVariableLength);
    u8 i = 0u;
    for (; i < clamped; ++i) {
        dest[i] = text[i];
    }
    dest[i] = kStringEnd;
}

// Resolves a packed shared-message resource_id against base (table of u32 group offsets,
// each pointing to a table of u16 string offsets relative to that group).
[[nodiscard]] inline SharedMessageEntry resolve_shared_message(u8* base, u32 resource_id) noexcept {
    const u32 group = (resource_id >> 14u) & 3u;
    const u32 group_word = (resource_id >> 12u) & 0xCu;
    const u32 index = resource_id & 0x3FFFu;

    const u8* entry_ptr = base + group_word;
    const u32 group_offset = static_cast<u32>(entry_ptr[0]) | (static_cast<u32>(entry_ptr[1]) << 8u) |
                             (static_cast<u32>(entry_ptr[2]) << 16u) | (static_cast<u32>(entry_ptr[3]) << 24u);
    u8* group_ptr = base + group_offset;

    const u8* offset_ptr = group_ptr + (static_cast<std::size_t>(index) * 2u);
    const u16 string_offset = static_cast<u16>(static_cast<u16>(offset_ptr[0]) |
                                               static_cast<u16>(static_cast<u16>(offset_ptr[1]) << 8u));
    return SharedMessageEntry{
        .text = group_ptr + string_offset,
        .group = group,
        .index = index,
    };
}

// Steps a list window's nibble-packed scroll state (hi: direction 1=down, 0xF=up; lo: pixel phase)
// and returns the first row index to draw.
inline i32 step_scroll_list(u8& first_row, u8& scroll_y, u8& extra_rows, u8& scroll) noexcept {
    const u8 state = scroll;
    u8 lo = static_cast<u8>(state & 0x0Fu);
    u8 hi = static_cast<u8>(state >> 4u);
    u8 ret = 0u;

    if (hi == 1u) {
        if (lo == 0u) {
            first_row = static_cast<u8>(first_row + 1u);
        }
        lo = static_cast<u8>((static_cast<u32>(lo) + 4u) % 12u);
        if (lo == 0u) {
            hi = 0u;
            scroll_y = 0u;
            extra_rows = 0u;
            ret = first_row;
        } else {
            scroll_y = static_cast<u8>(0u - lo);
            extra_rows = 1u;
            ret = static_cast<u8>(first_row - 1u);
        }
    } else if (hi == 0x0Fu) {
        if (lo == 0u) {
            first_row = static_cast<u8>(first_row - 1u);
            lo = 8u;
        } else {
            lo = static_cast<u8>(lo - 4u);
        }
        if (lo == 0u) {
            hi = 0u;
            scroll_y = 0u;
            extra_rows = 0u;
        } else {
            scroll_y = static_cast<u8>(0u - lo);
            extra_rows = 1u;
        }
        ret = first_row;
    } else {
        scroll_y = 0u;
        extra_rows = 0u;
        ret = first_row;
    }

    scroll = static_cast<u8>(lo + static_cast<u8>(hi << 4u));
    return static_cast<i32>(ret);
}

} // namespace bof3::ui
