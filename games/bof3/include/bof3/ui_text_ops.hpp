#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace bof3::ui_text_ops {

// Fixed LP64 offsets verified against `objdump -dr` of native_game objects.
inline constexpr std::size_t kSysThread2StateOffset = 0x120u;
inline constexpr std::size_t kSysThread2ModeOffset = 0x180u;
inline constexpr std::size_t kUIModeLocalCount = 21u;
inline constexpr u32 kUiThreadSlot = 2u;

// PSX GPU primitive offsets and constants verified against `objdump -dr`.
inline constexpr std::size_t kPrimRgb0Offset = 0x08u;
inline constexpr std::size_t kPrimX0Offset = 0x0Cu;
inline constexpr std::size_t kPrimY0Offset = 0x0Eu;
inline constexpr std::size_t kPrimU0Offset = 0x10u;
inline constexpr std::size_t kPrimV0Offset = 0x11u;
inline constexpr std::size_t kPrimClutOffset = 0x12u;
inline constexpr std::size_t kSprtWOffset = 0x14u;
inline constexpr std::size_t kSprtHOffset = 0x16u;
inline constexpr std::size_t kPolyX1Offset = 0x14u;
inline constexpr std::size_t kPolyY1Offset = 0x16u;
inline constexpr std::size_t kPolyU1Offset = 0x18u;
inline constexpr std::size_t kPolyV1Offset = 0x19u;
inline constexpr std::size_t kPolyTPageOffset = 0x1Au;
inline constexpr std::size_t kPolyX2Offset = 0x1Cu;
inline constexpr std::size_t kPolyY2Offset = 0x1Eu;
inline constexpr std::size_t kPolyU2Offset = 0x20u;
inline constexpr std::size_t kPolyV2Offset = 0x21u;
inline constexpr std::size_t kPolyX3Offset = 0x24u;
inline constexpr std::size_t kPolyY3Offset = 0x26u;
inline constexpr std::size_t kPolyU3Offset = 0x28u;
inline constexpr std::size_t kPolyV3Offset = 0x29u;

inline constexpr i32 kGfxLayerUi = 1;
inline constexpr i32 kSizeDrMode = 0x10;
inline constexpr i32 kSizeSprt = 0x18;
inline constexpr i32 kSizePolyFt4 = 0x2C;

inline constexpr u16 kSpriteClutDefault = 0x784Bu; // GetClut(176, 481)
inline constexpr u16 kSpriteClutAlt = 0x7888u;     // GetClut(128, 482)
inline constexpr i32 kSpriteTPageX832 = 832;
inline constexpr i32 kSpriteTPageX896 = 896;
inline constexpr i32 kSpriteTPageY = 256;
inline constexpr u8 kSpriteRunEnd = 0xFFu;

inline constexpr u8 kIconSecondPageFirst = 12u;
inline constexpr u8 kIconLast = 20u;
inline constexpr std::size_t kIconCount = 21u;
inline constexpr u8 kIconCellSize = 16u;
inline constexpr u8 kIconClutColumnMask = 0x3Fu;
inline constexpr u16 kIconClutBase = 0x7800u;
inline constexpr u16 kIconFontTPage = 0x0Fu;
inline constexpr u16 kIconAltTPage = 0x1Eu;

struct UvRect {
    u8 u = 0u;
    u8 v = 0u;
    u8 w = 0u;
    u8 h = 0u;
};

struct SpriteRunPart {
    i8 dx = 0;
    i8 dy = 0;
    u8 sprite_id = 0u;
};

using CallbackFn = void (*)(void);
using ThreadRegisterFn = void (*)(u32 slot, CallbackFn fn);
using ThreadWaitFn = void (*)(u32 frames);
using GetRectFn = UvRect* (*)(u8 sprite_id, u8 flags);
using SpriteDrawFn = void (*)(i16 x, i16 y, u8 sprite_id, u8 flags);
using GetTPageFn = u16 (*)(i32 tp, i32 abr, i32 x, i32 y);
using SetDrawModeFn = void (*)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw);
using SetPrimFn = void (*)(void* prim);
using SetSemiTransFn = void (*)(void* prim, i32 abe);
using AddPrimFn = void (*)(i32 layer, i32 size);

struct GfxCallbacks {
    u8* const* prim_cursor = nullptr;
    SetPrimFn set_sprt = nullptr;
    SetPrimFn set_poly_ft4 = nullptr;
    SetSemiTransFn set_semi_trans = nullptr;
    SetDrawModeFn set_draw_mode = nullptr;
    GetTPageFn get_tpage = nullptr;
    AddPrimFn add_prim = nullptr;
};

[[nodiscard]] inline u16 read_u16(const u8* ptr) noexcept {
    u16 value = 0u;
    std::memcpy(&value, ptr, sizeof(value));
    return value;
}

inline void write_u16(u8* ptr, u16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

inline void write_i16(u8* ptr, i16 value) noexcept {
    std::memcpy(ptr, &value, sizeof(value));
}

// UI_ModeSet: sets thread 2 local mode and registers dispatcher when thread 2 is idle.
inline void mode_set(u8* sys_threads, u16 local_mode, ThreadRegisterFn register_fn, CallbackFn dispatch_fn) {
    if (read_u16(sys_threads + kSysThread2StateOffset) != 0u) {
        return;
    }
    write_u16(sys_threads + kSysThread2ModeOffset, static_cast<u16>(local_mode & 0xFFu));
    register_fn(kUiThreadSlot, dispatch_fn);
}

// UI_ModeSetWait: installs the local mode and waits until thread 2 returns to idle.
inline void mode_set_wait(u8* sys_threads, u16 local_mode, ThreadRegisterFn register_fn, CallbackFn dispatch_fn,
                          ThreadWaitFn wait_fn) {
    if (read_u16(sys_threads + kSysThread2StateOffset) != 0u) {
        return;
    }
    write_u16(sys_threads + kSysThread2ModeOffset, static_cast<u16>(local_mode & 0xFFu));
    register_fn(kUiThreadSlot, dispatch_fn);
    while (read_u16(sys_threads + kSysThread2StateOffset) != 0u) {
        wait_fn(1u);
    }
}

// UI_ModeDispatchLocal: snapshots the 21-entry handler table before invoking the selected mode entry.
inline void mode_dispatch_local(const std::array<CallbackFn, kUIModeLocalCount>& table, const u8* sys_threads) {
    const CallbackFn fn = table[read_u16(sys_threads + kSysThread2ModeOffset)];
    fn();
}

// UI_SpriteGetRect: returns the UV rectangle for sprite_id from the 832 (flags != 0) or 896 page table.
[[nodiscard]] inline UvRect* sprite_get_rect(UvRect* rects_832, UvRect* rects_896, u8 sprite_id, u8 flags) noexcept {
    return (flags != 0u) ? (rects_832 + sprite_id) : (rects_896 + sprite_id);
}

// UI_SpriteDraw: emits a neutral non-semi-transparent SPRT primitive for sprite_id at (x, y).
inline void sprite_draw(i16 x, i16 y, u8 sprite_id, u8 flags, GetRectFn get_rect, const GfxCallbacks& gfx) {
    const UvRect* rect = get_rect(sprite_id, static_cast<u8>(flags & 0x1u));
    u8* prim = *gfx.prim_cursor;
    gfx.set_sprt(prim);
    gfx.set_semi_trans(prim, 0);
    write_i16(prim + kPrimX0Offset, x);
    write_i16(prim + kPrimY0Offset, y);
    prim[kPrimU0Offset] = rect->u;
    prim[kPrimV0Offset] = rect->v;
    write_i16(prim + kSprtWOffset, static_cast<i16>(rect->w));
    write_i16(prim + kSprtHOffset, static_cast<i16>(rect->h));
    prim[kPrimRgb0Offset] = 0x80u;
    prim[kPrimRgb0Offset + 1u] = 0x80u;
    prim[kPrimRgb0Offset + 2u] = 0x80u;
    write_u16(prim + kPrimClutOffset, ((flags & 0x2u) == 0u) ? kSpriteClutDefault : kSpriteClutAlt);
    gfx.add_prim(kGfxLayerUi, kSizeSprt);
}

// UI_SpriteDrawRun: emits a DR_MODE for the run's texture page, then draws each part until sprite_id == 0xFF.
inline void sprite_draw_run(i16 base_x, i16 base_y, const SpriteRunPart* run, u8 flags, const GfxCallbacks& gfx,
                            SpriteDrawFn draw_sprite) {
    const i32 tpage_x = ((flags & 0x1u) != 0u) ? kSpriteTPageX832 : kSpriteTPageX896;
    const u16 tpage = gfx.get_tpage(0, 0, tpage_x, kSpriteTPageY);
    gfx.set_draw_mode(*gfx.prim_cursor, 0, 0, static_cast<i32>(tpage), nullptr);
    gfx.add_prim(kGfxLayerUi, kSizeDrMode);

    const SpriteRunPart* cursor = run;
    while (cursor->sprite_id != kSpriteRunEnd) {
        const i16 x = static_cast<i16>(base_x + (static_cast<i32>(cursor->dx) * 8));
        const i16 y = static_cast<i16>(base_y + (static_cast<i32>(cursor->dy) * 8));
        draw_sprite(x, y, cursor->sprite_id, flags);
        ++cursor;
    }
}

// UI_IconDrawCell: emits a DR_MODE and POLY_FT4 cell from the 21-entry icon CLUT column table.
inline void icon_draw_cell(const std::array<u8, kIconCount>& clut_columns, u8 index, u16 x, u16 y, u8 width, u8 height,
                           u8 shade, const GfxCallbacks& gfx) {
    const u16 tpage = (index < kIconSecondPageFirst) ? kIconFontTPage : kIconAltTPage;
    gfx.set_draw_mode(*gfx.prim_cursor, 0, 0, static_cast<i32>(tpage), nullptr);
    gfx.add_prim(kGfxLayerUi, kSizeDrMode);

    u8* prim = *gfx.prim_cursor;
    gfx.set_poly_ft4(prim);

    u8 u = 0xA8u;
    u8 v = 0xF0u;
    u8 cell_w = static_cast<u8>(kIconCellSize - 1u);
    u8 cell_h = static_cast<u8>(kIconCellSize - 1u);
    if (index < kIconSecondPageFirst) {
        u = static_cast<u8>(0x38u + (static_cast<u32>(index) * static_cast<u32>(kIconCellSize)));
        v = 0xE8u;
        cell_w = kIconCellSize;
        cell_h = kIconCellSize;
    } else if (index < kIconLast) {
        u = static_cast<u8>(
            0x78u + (static_cast<u32>(index - kIconSecondPageFirst) * static_cast<u32>(kIconCellSize)));
        v = 0xD0u;
        cell_w = kIconCellSize;
        cell_h = kIconCellSize;
    }

    const u16 x1 = static_cast<u16>(x + width);
    const u16 y1 = static_cast<u16>(y + height);
    const u8 u1 = static_cast<u8>(u + cell_w);
    const u8 v1 = static_cast<u8>(v + cell_h);

    prim[kPrimRgb0Offset] = shade;
    prim[kPrimRgb0Offset + 1u] = shade;
    prim[kPrimRgb0Offset + 2u] = shade;
    write_u16(prim + kPrimX0Offset, x);
    write_u16(prim + kPrimY0Offset, y);
    write_u16(prim + kPolyX1Offset, x1);
    write_u16(prim + kPolyY1Offset, y);
    write_u16(prim + kPolyX2Offset, x);
    write_u16(prim + kPolyY2Offset, y1);
    write_u16(prim + kPolyX3Offset, x1);
    write_u16(prim + kPolyY3Offset, y1);

    prim[kPrimU0Offset] = u;
    prim[kPrimV0Offset] = v;
    prim[kPolyU1Offset] = u1;
    prim[kPolyV1Offset] = v;
    prim[kPolyU2Offset] = u;
    prim[kPolyV2Offset] = v1;
    prim[kPolyU3Offset] = u1;
    prim[kPolyV3Offset] = v1;

    write_u16(prim + kPolyTPageOffset, tpage);
    write_u16(prim + kPrimClutOffset,
              static_cast<u16>((static_cast<u16>(clut_columns[index] & kIconClutColumnMask)) | kIconClutBase));
    gfx.add_prim(kGfxLayerUi, kSizePolyFt4);
}

} // namespace bof3::ui_text_ops
