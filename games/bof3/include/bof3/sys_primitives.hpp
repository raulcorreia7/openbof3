#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <span>

namespace bof3::sys {

// Hook event IDs fired by SYS_SetFlag, SYS_ClearFlag and SYS_ToggleFlag.
inline constexpr i32 kFlagSetHook = 224;
inline constexpr i32 kFlagClearHook = 229;
inline constexpr i32 kFlagToggleHook = 230;

// PSX GTE fixed-point 1.0 (12 fractional bits).
inline constexpr i16 kFixedOne = 4096;

// Retail text control bytes and encoded-name length limit for Game_ReadCommand.
inline constexpr u8 kStringEnd = 0x00u;
inline constexpr u8 kStringSkip = 0x12u;
inline constexpr u8 kStringSkipAlt = 0x13u;
inline constexpr u8 kStringNum = 0x15u;
inline constexpr u32 kTextNameMaxLength = 12u;

// Panel sort row matching PSX decomp layout (12 bytes on 32-bit, 24 bytes on LP64).
struct PanelSortItem {
    u8* primitive = nullptr;
    u16 z = 0;
    u16 tagged_z = 0;
    u8* work = nullptr;
};

static_assert(sizeof(PanelSortItem) == (sizeof(void*) == 4 ? 12 : 24));

// PSX GTE MATRIX layout (3x3 short rotation/scale plus 3x int32 translation).
struct Matrix {
    i16 m[3][3];
    i32 t[3];
};

static_assert(sizeof(Matrix) == 32);
static_assert(offsetof(Matrix, t) == 20);

// PSX DVECTOR / Pos2 layout.
struct Pos2 {
    i16 vx;
    i16 vy;
};

static_assert(sizeof(Pos2) == 4);

// Control opcodes for the area setup script stream.
enum class SetupControl : u8 {
    If = 0xF0u,
    IfNot = 0xF1u,
    IfChain = 0xF4u,
    ChainEnd = 0xF5u,
    ChainElseIf = 0xF6u,
    ChainElse = 0xF7u,
    ChainBranchEnd = 0xF8u,
    SetScenarioIdByte = 0xF9u,
    SetScenarioID = 0xFAu,
    BlockElse = 0xFDu,
    BlockEnd = 0xFEu,
    StreamEnd = 0xFFu,
};

using SetupCallback = u8* (*)(u8*);

// Sets bit (bit_index & 0xFF) in byte array bits and returns the masked bit index.
inline u32 set_flag_bit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> 3u] = static_cast<u8>(bytes[masked >> 3u] | static_cast<u8>(1u << (masked & 7u)));
    return masked;
}

// Clears bit (bit_index & 0xFF) in byte array bits and returns the masked bit index.
inline u32 clear_flag_bit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & 0xFFu;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> 3u] = static_cast<u8>(bytes[masked >> 3u] & static_cast<u8>(~(1u << (masked & 7u))));
    return masked;
}

// Returns bit (static_cast<u32>(bit_index) & 0xFF) of byte array bits as 0 or 1.
[[nodiscard]] inline i32 test_flag_bit(const void* bits, i32 bit_index) noexcept {
    const u32 masked = static_cast<u32>(bit_index) & 0xFFu;
    const auto* bytes = static_cast<const u8*>(bits);
    return static_cast<i32>((static_cast<u32>(bytes[masked >> 3u]) >> (masked & 7u)) & 1u);
}

// Toggles bit bit_index in byte array bits.
inline void toggle_flag_bit(void* bits, u8 bit_index) noexcept {
    auto* bytes = static_cast<u8*>(bits);
    bytes[bit_index >> 3u] = static_cast<u8>(bytes[bit_index >> 3u] ^ static_cast<u8>(1u << (bit_index & 7u)));
}

// Front-to-back byte copy; no-op when count <= 0. Preserves overlapping forward propagation.
inline void copy_bytes_forward(u8* dest, const u8* src, i32 count) noexcept {
    for (i32 i = 0; i < count; ++i) {
        dest[i] = src[i];
    }
}

// Copies at most (limit & 0xFF) bytes from src to dest, stopping at NUL, and always NUL-terminates dest.
inline void copy_string(u8* dest, const u8* src, i32 limit) noexcept {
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

// Swaps two PanelSortItem entries (12 bytes on 32-bit PSX, 24 bytes on LP64).
constexpr void swap_panel_sort_items(PanelSortItem& a, PanelSortItem& b) noexcept {
    const PanelSortItem held = b;
    b = a;
    a = held;
}

// Sets the 3x3 diagonal of matrix to kFixedOne (4096) and off-diagonals to 0 without touching t[3].
constexpr void set_identity(Matrix& matrix) noexcept {
    matrix.m[0][0] = kFixedOne;
    matrix.m[0][1] = 0;
    matrix.m[0][2] = 0;
    matrix.m[1][0] = 0;
    matrix.m[1][1] = kFixedOne;
    matrix.m[1][2] = 0;
    matrix.m[2][0] = 0;
    matrix.m[2][1] = 0;
    matrix.m[2][2] = kFixedOne;
}

// Cross product of (first_point - origin) and (second_point - first_point),
// truncated to signed 16-bit before sign-extending to 32-bit to match retail cwtl.
[[nodiscard]] constexpr i32 triangle_winding(const Pos2& origin, const Pos2& first_point,
                                             const Pos2& second_point) noexcept {
    const u32 dx1 = static_cast<u32>(static_cast<i32>(first_point.vx) - static_cast<i32>(origin.vx));
    const u32 dy2 = static_cast<u32>(static_cast<i32>(second_point.vy) - static_cast<i32>(first_point.vy));
    const u32 dy1 = static_cast<u32>(static_cast<i32>(first_point.vy) - static_cast<i32>(origin.vy));
    const u32 dx2 = static_cast<u32>(static_cast<i32>(second_point.vx) - static_cast<i32>(first_point.vx));
    const u16 wrapped = static_cast<u16>((dx1 * dy2) - (dy1 * dx2));
    return static_cast<i32>(static_cast<i16>(wrapped));
}

// Counts visible glyphs in an encoded item/ability name (up to 12 raw bytes),
// skipping operand bytes of two-byte text control codes (0x12, 0x13, 0x15).
[[nodiscard]] inline i32 count_command_glyphs(const u8* command_stream) noexcept {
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

inline u8* skip_setup_if(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;
inline u8* skip_setup_if_chain(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;

// Steps over one area setup control record without running it.
inline u8* skip_setup_branch(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    switch (static_cast<SetupControl>(script[0])) {
    case SetupControl::If:
    case SetupControl::IfNot:
        return skip_setup_if(script, opcode_lengths);
    case SetupControl::IfChain:
        return skip_setup_if_chain(script, opcode_lengths);
    case SetupControl::SetScenarioIdByte:
        return script + 2;
    case SetupControl::SetScenarioID:
        return script + 1;
    default:
        return script;
    }
}

// Steps over a 0xF0 or 0xF1 area setup block up to and including its 0xFE end opcode.
inline u8* skip_setup_if(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    u8* cursor = script + 3;
    u8 opcode = *cursor;
    while (opcode != static_cast<u8>(SetupControl::BlockEnd)) {
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            if (opcode < static_cast<u8>(SetupControl::BlockElse)) {
                cursor = skip_setup_branch(cursor, opcode_lengths);
            }
            if (*cursor == static_cast<u8>(SetupControl::BlockElse)) {
                ++cursor;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
        opcode = *cursor;
    }
    return cursor + 1;
}

// Steps over a 0xF4 area setup if-chain up to and including its 0xF5 end opcode.
inline u8* skip_setup_if_chain(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    u8* cursor = script + 2;
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::ChainEnd:
                return cursor + 1;
            case SetupControl::ChainElseIf:
                cursor += 2;
                break;
            case SetupControl::ChainElse:
            case SetupControl::ChainBranchEnd:
                ++cursor;
                break;
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = skip_setup_branch(cursor, opcode_lengths);
                break;
            default:
                break;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
    }
}

// Steps over one if-chain branch up to its 0xF8 end opcode, or stops at the next 0xF6 else-if.
inline u8* skip_setup_chain_body(u8* cursor, std::span<const u8, 16> opcode_lengths) noexcept {
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = skip_setup_branch(cursor, opcode_lengths);
                break;
            case SetupControl::ChainElseIf:
                return cursor;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                break;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
    }
}

// Runs the records of one if-chain branch up to and including its 0xF8 end opcode.
inline u8* run_setup_chain_body(u8* cursor, SetupCallback run_branch, SetupCallback run_record) {
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = run_branch(cursor);
                break;
            case SetupControl::ChainElseIf:
                cursor += 2;
                break;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                break;
            }
        } else {
            cursor = run_record(cursor);
        }
    }
}

} // namespace bof3::sys
