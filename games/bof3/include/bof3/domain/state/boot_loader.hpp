#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstring>

namespace bof3::domain::state {

inline constexpr i32 kScreenHalfWidth = 160;
inline constexpr i32 kMissingFileTextY = 100;
inline constexpr i32 kMissingFileIdY = 116;

using DrawGlyphFn = void (*)(i32 x, i32 y, i32 mode, const u8* text);
using FormatIdFn = void (*)(char* out, const char* fmt, u8 b0, u8 b1, u8 b2);
using WaitTicksFn = void (*)(u32 ticks);

// Performs one iteration of the missing-file overlay loop.
inline void show_file_not_found_step(const u8* missing_text, const char* id_format, char* format_buffer,
                                     const u8* scratch_bytes, DrawGlyphFn draw_glyph, FormatIdFn format_id,
                                     WaitTicksFn thread_wait) {
    draw_glyph(kScreenHalfWidth, kMissingFileTextY, 0, missing_text);
    format_id(format_buffer, id_format, scratch_bytes[0], scratch_bytes[1], scratch_bytes[2]);
    draw_glyph(kScreenHalfWidth, kMissingFileIdY, 0, reinterpret_cast<const u8*>(format_buffer));
    thread_wait(1u);
}

struct ExeLoadOps {
    u8* sector_buffer = nullptr;
    u8* exe_header = nullptr;
    usize exe_header_size = 0u;
    i32 (*search_file)(void* file, const char* path) = nullptr;
    void (*set_loc)(const void* file) = nullptr;
    void (*set_loc_next)(void* file) = nullptr;
    void (*read_cd)(i32 sectors, void* dst, i32 mode) = nullptr;
    i32 (*read_sync)() = nullptr;
    void (*vsync)() = nullptr;
    u32 (*exe_size)(const u8* header) = nullptr;
    void* (*exe_load_addr)(const u8* header) = nullptr;
};

inline i32 wait_read_cd(const ExeLoadOps& ops, i32 size, void* buffer, i32 mode) {
    const i32 rounded = (size + 0x7FF < 0) ? (size + 0xFFE) : (size + 0x7FF);
    ops.read_cd(rounded >> 11, buffer, mode);
    for (;;) {
        const i32 status = ops.read_sync();
        if (status <= 0) {
            return status;
        }
        ops.vsync();
    }
}

inline i32 load_exe(const ExeLoadOps& ops, const char* path) {
    std::array<u8, 32> file{};
    constexpr i32 kCdMode = 0x80;
    constexpr i32 kSectorBytes = 0x800;
    for (i32 attempt = 0; attempt < 10; ++attempt) {
        if (ops.search_file(file.data(), path) == 0) {
            continue;
        }
        ops.set_loc(file.data());
        if (wait_read_cd(ops, kSectorBytes, ops.sector_buffer, kCdMode) != 0) {
            continue;
        }
        std::memcpy(ops.exe_header, ops.sector_buffer, ops.exe_header_size);
        ops.set_loc_next(file.data());
        if (wait_read_cd(ops, static_cast<i32>(ops.exe_size(ops.exe_header)), ops.exe_load_addr(ops.exe_header),
                         kCdMode) == 0) {
            return 0;
        }
    }
    return -1;
}

} // namespace bof3::domain::state
