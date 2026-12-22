#pragma once

#include <bof3/types.hpp>

#include <cstddef>

namespace bof3::area {

// Fixed PSX addresses verified against decomp include/area/area.h and objdump -dr.
inline constexpr u32 kAreaMapBundleAddr = 0x80104000u;
inline constexpr u32 kAreaHeightArenaAddr = 0x80032000u;
inline constexpr usize kAreaCameraMatrixOffset = 0x10u;

// Verified LP64 Actor layout for Script_FindSlot (30 field actor rows, stride 0xA8, vars[3] at 0x06).
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorVars3Offset = 0x06u;
inline constexpr u32 kFieldActorCount = 30u;
inline constexpr u8 kActorScriptSlotMode = 10u;

// Area setup script control opcodes (src/engine/area/map/map.h).
inline constexpr u8 kSetupControlChainEnd = 0xF5u;
inline constexpr u8 kSetupControlChainElseIf = 0xF6u;
inline constexpr u8 kSetupControlChainElse = 0xF7u;

inline constexpr i32 kScreenWidth = 320;
inline constexpr i32 kScreenHeight = 240;

using HeightSampleFn = i16 (*)(i32 x, i32 y);
using ProjectPosFn = u16* (*)(u16* out, i32 x, i32 y, i32 view_height);
using SetupRecordFn = void (*)(u8* script);
using SetupBranchFn = u8* (*)(u8* script);
using SetupTestFn = bool (*)(u8** cursor);

struct SetupRecordHandlers {
    SetupRecordFn spawn_from_record;
    SetupRecordFn spawn_no_route;
    SetupRecordFn spawn_attached;
    SetupRecordFn spawn_voiced;
    SetupRecordFn spawn_with_action;
    SetupRecordFn spawn_attached_fixed_flags;
    SetupRecordFn spawn_party_from_record;
    SetupRecordFn spawn_battle_entry;
    SetupRecordFn spawn_blocker;
    SetupRecordFn spawn_search_spot;
    SetupRecordFn spawn_from_def_row;
    SetupRecordFn spawn_party_from_def_row;
    SetupRecordFn scroll_init_route;
    SetupRecordFn set_entity_callback;
    SetupRecordFn create_actor;
};

using MatrixMul2Fn = void* (*)(void* m0, void* m1);
using MatrixSetFn = void (*)(void* m);

// Reads the 4-bit nibble width value at (map_column, map_row) from the height arena.
// Returns 0 when either coordinate (masked to 16 bits) is out of bounds.
[[nodiscard]] constexpr u32 area_get_width(i32 map_column, i32 map_row, u8 bundle_width, u8 bundle_height,
                                           const u8* height_arena) noexcept {
    const auto col = static_cast<u32>(map_column) & 0xFFFFu;
    const auto row = static_cast<u32>(map_row) & 0xFFFFu;
    if (col >= static_cast<u32>(bundle_width) || row >= static_cast<u32>(bundle_height)) {
        return 0u;
    }
    const i32 row_s16 = static_cast<i16>(static_cast<u16>(row));
    const i32 index =
        static_cast<i32>(static_cast<u32>(map_column) + static_cast<u32>(static_cast<i32>(bundle_width) * row_s16));
    const auto tile = static_cast<u16>(static_cast<u32>(index) & 0xFFFFu);
    const auto offset = static_cast<usize>(tile >> 1u);
    const u8 packed = height_arena[offset];
    if ((tile & 1u) != 0u) {
        return static_cast<u32>(packed & 0x0Fu);
    }
    return static_cast<u32>((packed >> 4u) & 0x0Fu);
}

// Checks whether the 4 rotated footprint corners around (x, y) project inside 320x240,
// then verifies the final re-sampled corner sits at least 8 pixels below height.
[[nodiscard]] inline bool is_footprint_on_screen(i32 x, i32 y, i32 reach, i32 height, HeightSampleFn sample_height,
                                                 ProjectPosFn project_pos) {
    u16 halves[2]{};
    const auto reach_byte = static_cast<u32>(reach) & 0xFFu;
    i32 step = static_cast<i32>((reach_byte + 1u) << 14u);
    i32 prev = step;
    for (u32 count = 0u; count < 4u; ++count) {
        const i32 bx = static_cast<i32>(static_cast<u32>(x) + static_cast<u32>(prev));
        const i32 by = static_cast<i32>(static_cast<u32>(y) + static_cast<u32>(step));
        const i32 z = static_cast<i32>(static_cast<u32>(static_cast<i32>(sample_height(bx, by))) << 16u);
        (void)project_pos(halves, bx, by, z);
        if (static_cast<i32>(halves[0]) >= kScreenWidth || static_cast<i32>(halves[1]) >= kScreenHeight) {
            return false;
        }
        const i32 saved = prev;
        prev = step;
        step = static_cast<i32>(0u - static_cast<u32>(saved));
    }
    const i32 bx = static_cast<i32>(static_cast<u32>(x) + static_cast<u32>(prev));
    const i32 by = static_cast<i32>(static_cast<u32>(y) + static_cast<u32>(step));
    const i32 z = static_cast<i32>(static_cast<u32>(static_cast<i32>(sample_height(bx, by))) << 16u);
    (void)project_pos(halves, bx, by, z);
    const i32 sy = static_cast<i32>(static_cast<i16>(halves[1]));
    const i32 height_byte = static_cast<i32>(static_cast<u32>(height) & 0xFFu);
    return (sy - height_byte) >= 8;
}

// Absolute value of a signed 16-bit delta matching two's-complement wrap for -32768.
[[nodiscard]] constexpr i16 abs_delta(i16 value) noexcept {
    if (value < 0) {
        return static_cast<i16>(static_cast<u16>(0u - static_cast<u16>(value)));
    }
    return value;
}

// Sign of the low 16 bits of delta interpreted as a signed 16-bit integer (-1, 0, or 1).
[[nodiscard]] constexpr i32 sign_of_delta(i32 delta) noexcept {
    const i32 shifted = static_cast<i32>(static_cast<u32>(delta) << 16u);
    if (shifted > 0) {
        return 1;
    }
    if (shifted < 0) {
        return -1;
    }
    return 0;
}

// Writes code's low byte into the area cell code buffer at ((s16)column, (s16)row).
inline void cell_set_code(u8* cell_codes, u8 bundle_width, i32 column, i32 row, i32 code) noexcept {
    const i32 row_s16 = static_cast<i16>(static_cast<u16>(static_cast<u32>(row) & 0xFFFFu));
    const i32 col_s16 = static_cast<i16>(static_cast<u16>(static_cast<u32>(column) & 0xFFFFu));
    const auto row_offset = static_cast<isize>(row_s16) * static_cast<isize>(bundle_width);
    cell_codes[row_offset + static_cast<isize>(col_s16)] = static_cast<u8>(static_cast<u32>(code) & 0xFFu);
}

// Runs the first holding branch of a 0xF4 setup if-chain and returns the byte past 0xF5.
// Preserves the exact retail control loop semantics of area_setup_skip_branch.c.
[[nodiscard]] inline u8* run_setup_if_chain(u8* script, const SetupTestFn* tests, SetupBranchFn run_body,
                                            SetupBranchFn skip_body) {
    u8 flag = 1u;
    const auto lead = static_cast<i8>(*script++);
    const SetupTestFn handler = tests[lead];
    for (;;) {
        const u8 op = *script;
        if (op == kSetupControlChainEnd) {
            break;
        }
        if (op == kSetupControlChainElseIf) {
            script += 1;
            if (flag != 0u) {
                if (handler(&script)) {
                    flag = 0u;
                    script += 1;
                    script = run_body(script);
                } else {
                    script += 1;
                    script = skip_body(script);
                }
            } else {
                script += 1;
                script = skip_body(script);
            }
        }
        if (*script != kSetupControlChainElse) {
            continue;
        }
        script += 1;
        if (flag != 0u) {
            flag = 0u;
            script = run_body(script);
        } else {
            script = skip_body(script);
        }
    }
    script += 1;
    return script;
}

// Dispatches one setup record (high nibble 0x0..0xE, else SpawnFromRecord) and advances by opcode_lengths[nibble].
[[nodiscard]] inline u8* run_setup_record(u8* script, const u8* opcode_lengths, const SetupRecordHandlers& handlers) {
    const u32 kind = static_cast<u32>(script[0] >> 4u);
    switch (kind) {
    case 0xEu:
        handlers.create_actor(script);
        break;
    case 0xDu:
        handlers.set_entity_callback(script);
        break;
    case 0xCu:
        handlers.scroll_init_route(script);
        break;
    case 0x5u:
        handlers.spawn_attached_fixed_flags(script);
        break;
    case 0xBu:
        handlers.spawn_party_from_def_row(script);
        break;
    case 0xAu:
        handlers.spawn_from_def_row(script);
        break;
    case 0x6u:
        handlers.spawn_party_from_record(script);
        break;
    case 0x7u:
        handlers.spawn_battle_entry(script);
        break;
    case 0x9u:
        handlers.spawn_search_spot(script);
        break;
    case 0x4u:
        handlers.spawn_with_action(script);
        break;
    case 0x3u:
        handlers.spawn_voiced(script);
        break;
    case 0x2u:
        handlers.spawn_attached(script);
        break;
    case 0x8u:
        handlers.spawn_blocker(script);
        break;
    case 0x1u:
        handlers.spawn_no_route(script);
        break;
    case 0x0u:
    default:
        handlers.spawn_from_record(script);
        break;
    }
    return script + opcode_lengths[script[0] >> 4u];
}

// Resolves a script actor slot code: low 6 bits + 0x1E when bit 0x80 is clear; otherwise scans the
// first 30 actor rows for matching vars[3] == 10 and returns the match count (or raw key if absent).
[[nodiscard]] constexpr i8 script_find_slot(i32 code, const u8* actors, usize actor_stride = kActorStride,
                                            usize vars3_offset = kActorVars3Offset) noexcept {
    u8 result = static_cast<u8>(static_cast<u32>(code) & 0x3Fu);
    if ((static_cast<u32>(code) & 0x80u) == 0u) {
        return static_cast<i8>(result + 0x1Eu);
    }
    u32 count = 0u;
    for (u32 index = 0u; index < kFieldActorCount; ++index) {
        if (actors[(static_cast<usize>(index) * actor_stride) + vars3_offset] == kActorScriptSlotMode) {
            if ((count & 0xFFu) == static_cast<u32>(result)) {
                return static_cast<i8>(count & 0xFFu);
            }
            ++count;
        }
    }
    return static_cast<i8>(result);
}

// Composes matrix with camera_matrix in place and binds it as the GTE rotation and translation matrix.
inline void apply_camera_matrix(void* camera_matrix, void* matrix, MatrixMul2Fn mul_matrix2, MatrixSetFn set_rot_matrix,
                                MatrixSetFn set_trans_matrix) {
    (void)mul_matrix2(camera_matrix, matrix);
    set_rot_matrix(matrix);
    set_trans_matrix(matrix);
}

} // namespace bof3::area
