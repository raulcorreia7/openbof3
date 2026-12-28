#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::story {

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
u32 SetFlagBit(void* bits, u32 bit_index) noexcept;

// Clears bit (bit_index & 0xFF) in byte array bits and returns the masked bit index.
u32 ClearFlagBit(void* bits, u32 bit_index) noexcept;

// Returns bit (static_cast<u32>(bit_index) & 0xFF) of byte array bits as 0 or 1.
[[nodiscard]] i32 TestFlagBit(const void* bits, i32 bit_index) noexcept;

// Toggles bit bit_index in byte array bits.
void ToggleFlagBit(void* bits, u8 bit_index) noexcept;

// Front-to-back byte copy; no-op when count <= 0. Preserves overlapping forward propagation.
void CopyBytesForward(u8* dest, const u8* src, i32 count) noexcept;

// Copies at most (limit - 1) non-NUL bytes from src into dest[0..limit-1] and NUL-terminates dest.
// No-op when dest or src is null, or limit <= 0.
void CopyString(u8* dest, const u8* src, i32 limit) noexcept;

// Counts visible glyphs in an encoded item/ability name (up to 12 raw bytes),
// skipping operand bytes of two-byte text control codes (0x12, 0x13, 0x15).
[[nodiscard]] i32 CountCommandGlyphs(const u8* command_stream) noexcept;

} // namespace bof3::story
