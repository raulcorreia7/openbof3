#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::domain::scenario {

// Hook event IDs fired by SYS_SetFlag, SYS_ClearFlag and SYS_ToggleFlag.
inline constexpr i32 kFlagSetHook = 224;
inline constexpr i32 kFlagClearHook = 229;
inline constexpr i32 kFlagToggleHook = 230;

// Retail text control bytes and encoded-name length limit for Game_ReadCommand.
inline constexpr u8 kStringEnd = 0x00u;
inline constexpr u8 kStringSkip = 0x12u;
inline constexpr u8 kStringSkipAlt = 0x13u;
inline constexpr u8 kStringNum = 0x15u;
inline constexpr u32 kTextNameMaxLength = 12u;

// Sets bit (bit_index & 0xFF) in byte array bits and returns the masked bit index.
inline u32 SetFlagBit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> 3u] = static_cast<u8>(bytes[masked >> 3u] | static_cast<u8>(1u << (masked & 7u)));
    return masked;
}

// Clears bit (bit_index & 0xFF) in byte array bits and returns the masked bit index.
inline u32 ClearFlagBit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> 3u] = static_cast<u8>(bytes[masked >> 3u] & static_cast<u8>(~(1u << (masked & 7u))));
    return masked;
}

// Returns bit (static_cast<u32>(bit_index) & 0xFF) of byte array bits as 0 or 1.
[[nodiscard]] inline i32 TestFlagBit(const void* bits, i32 bit_index) noexcept {
    const u32 masked = static_cast<u32>(bit_index) & 0xFFu;
    const auto* bytes = static_cast<const u8*>(bits);
    return static_cast<i32>((static_cast<u32>(bytes[masked >> 3u]) >> (masked & 7u)) & 1u);
}

// Toggles bit bit_index in byte array bits.
inline void ToggleFlagBit(void* bits, u8 bit_index) noexcept {
    auto* bytes = static_cast<u8*>(bits);
    bytes[bit_index >> 3u] = static_cast<u8>(bytes[bit_index >> 3u] ^ static_cast<u8>(1u << (bit_index & 7u)));
}

// Front-to-back byte copy; no-op when count <= 0. Preserves overlapping forward propagation.
inline void CopyBytesForward(u8* dest, const u8* src, i32 count) noexcept {
    for (i32 i = 0; i < count; ++i) {
        dest[i] = src[i];
    }
}

// Copies at most (limit & 0xFF) bytes from src to dest, stopping at NUL, and always NUL-terminates dest.
inline void CopyString(u8* dest, const u8* src, i32 limit) noexcept {
    const u32 count = static_cast<u32>(limit) & 0xFFu;
    u32 index = 0u;
    while (index < count) {
        const u8 byte = src[index];
        if (byte == 0u) {
            break;
        }
        dest[index] = byte;
        ++index;
    }
    dest[index] = 0u;
}

// Counts visible glyphs in an encoded item/ability name (up to 12 raw bytes),
// skipping operand bytes of two-byte text control codes (0x12, 0x13, 0x15).
[[nodiscard]] inline i32 CountCommandGlyphs(const u8* command_stream) noexcept {
    const u8* cursor = command_stream;
    u32 count = 0u;
    u32 index = 0u;
    while (true) {
        const u8 command = *cursor;
        if (command == kStringEnd) {
            break;
        }
        ++count;
        if (command == kStringSkip || command == kStringSkipAlt || command == kStringNum) {
            cursor += 2;
            index += 2u;
        } else {
            cursor += 1;
            index += 1u;
        }
        if ((index & 0xFFu) >= kTextNameMaxLength) {
            break;
        }
    }
    return static_cast<i32>(count & 0xFFu);
}

} // namespace bof3::domain::scenario
