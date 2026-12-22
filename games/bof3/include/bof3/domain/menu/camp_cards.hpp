#pragma once

#include <bof3/domain/memory_io.hpp>

#include <array>

namespace bof3::domain::menu {

inline constexpr usize kSprtU0Offset = 0x10u;
inline constexpr usize kSprtV0Offset = 0x11u;
inline constexpr usize kSprtClutOffset = 0x12u;
inline constexpr usize kSprtWOffset = 0x14u;
inline constexpr usize kSprtHOffset = 0x16u;
inline constexpr usize kTileWOffset = 0x10u;
inline constexpr usize kTileHOffset = 0x12u;
inline constexpr i32 kCardPortCount = 2;
inline constexpr i32 kCardEventOk = 0;
inline constexpr i32 kCardEventNew = 1;
inline constexpr u8 kCardStatusMissing = 2u;
inline constexpr u8 kCardStatusFull = 3u;
inline constexpr u8 kCardStatusNoSave = 1u;
inline constexpr i32 kCardNameLen = 0x10;
inline constexpr usize kCardDirRowStride = 0x18u;
inline constexpr usize kCardDirSlotDigitOffset = 0x12u;
inline constexpr usize kCardDirSizeOffset = 0x14u;
inline constexpr u32 kCardBlockShift = 13u;
inline constexpr u32 kCardBlockMask = 0x1FFFu;
inline constexpr u8 kCardMaxBlocks = 15u;
inline constexpr u32 kCardPortShift = 8u;
inline constexpr usize kSaveSlotStride = 0x1Cu;
inline constexpr usize kSaveSlotCardIndexOffset = 0x15u;
inline constexpr u8 kSaveSlotEmpty = 0xFFu;
inline constexpr u8 kSaveSlotMaxCount = 6u;
inline constexpr i32 kSaveSlotReadLen = 0x1C;
inline constexpr i32 kSaveSlotReadOffset = 0xEA0;
inline constexpr i32 kShadowBandTpage = 0xDB;
inline constexpr i16 kShadowBandWidth = 320;
inline constexpr i16 kShadowBandHeight = 13;
inline constexpr u32 kMenuUiLayer = 1u;
inline constexpr u8 kMenuIconNeutralRgb = 32u;
inline constexpr usize kMenuIconEntryStride = 10u;
inline constexpr usize kMenuIconVOffset = 2u;
inline constexpr usize kMenuIconWOffset = 4u;
inline constexpr usize kMenuIconHOffset = 6u;
inline constexpr usize kMenuIconClutOffset = 8u;

inline i32 scan_save_cards(i32* port, const i32* status, const u8* directory, const u8* format, const u8* pattern,
                           void (*access)(i32, const void*, i32, i32, i32), u8 (*scan_dir)(const u8*, i32),
                           i32 (*cmp_n)(const u8*, const u8*, i32)) noexcept {
    std::array<u8, kCardPortCount> out{};
    for (*port = 0; *port < kCardPortCount; ++(*port)) {
        access(0, nullptr, 0, 0, 0);
        if (*status != kCardEventOk && *status != kCardEventNew) {
            out[static_cast<usize>(*port)] = kCardStatusMissing;
            continue;
        }
        const u8 count = scan_dir(pattern, kCardNameLen);
        u8 matched = 0u;
        u8 total = 0u;
        for (u8 i = 0u; i < count; ++i) {
            const u8* const row = directory + static_cast<usize>(i) * kCardDirRowStride;
            if (cmp_n(row, format, kCardNameLen) == 0) {
                matched = static_cast<u8>(matched + 1u);
            }
            const u32 size_word = read_at<u32>(row, kCardDirSizeOffset);
            const u32 blocks = (size_word >> kCardBlockShift) + ((size_word & kCardBlockMask) != 0u ? 1u : 0u);
            total = static_cast<u8>(total + blocks);
        }
        if (matched == 0u) {
            out[static_cast<usize>(*port)] = (total == kCardMaxBlocks) ? kCardStatusFull : kCardStatusNoSave;
        }
    }
    return static_cast<i32>((static_cast<u32>(out[0]) << kCardPortShift) | out[1]);
}

inline void clear_save_slots(u8* save_slots, u8 slot_count, const u8* directory,
                             void (*access)(i32, const void*, i32, i32, i32), const u8* arena_row) noexcept {
    save_slots[2u * kSaveSlotStride + kSaveSlotCardIndexOffset] = kSaveSlotEmpty;
    save_slots[1u * kSaveSlotStride + kSaveSlotCardIndexOffset] = kSaveSlotEmpty;
    save_slots[kSaveSlotCardIndexOffset] = kSaveSlotEmpty;
    for (u8 j = 0u; j < kSaveSlotMaxCount; ++j) {
        u8* const slot = save_slots + static_cast<usize>(j) * kSaveSlotStride;
        for (u8 i = 0u; i < slot_count; ++i) {
            const u8* const row = directory + static_cast<usize>(i) * kCardDirRowStride;
            if (static_cast<i32>(row[kCardDirSlotDigitOffset]) - '0' == static_cast<i32>(j)) {
                access(1, row, 1, kSaveSlotReadLen, kSaveSlotReadOffset);
                std::memcpy(static_cast<void*>(slot), static_cast<const void*>(arena_row), kSaveSlotStride);
                slot[kSaveSlotCardIndexOffset] = i;
            }
        }
    }
}

inline void draw_menu_shadow_band(u8** cursor, i16 tile_y, u8 color, void (*add_draw_mode)(i32),
                                  void (*set_tile)(void*), void (*set_semi_trans)(void*, i32),
                                  void (*gfx_add_prim)(u32, i32)) noexcept {
    add_draw_mode(kShadowBandTpage);
    u8* const tile = *cursor;
    set_tile(tile);
    set_semi_trans(tile, 1);
    write_at<i16>(tile, kPrimX0Offset, 0);
    write_at<i16>(tile, kPrimY0Offset, tile_y);
    write_at<i16>(tile, kTileWOffset, kShadowBandWidth);
    write_at<i16>(tile, kTileHOffset, kShadowBandHeight);
    write_rgb(tile, kPrimRgb0Offset, color, color, color);
    gfx_add_prim(kMenuUiLayer, static_cast<i32>(kPrimSizeTile));
}

inline void draw_menu_icon_sprite(u8** cursor, const u8* sprites, i16 x, i16 y, u8 icon, u8 layer,
                                  void (*set_sprt)(void*), u16 (*get_clut)(i32, i32),
                                  void (*gfx_add_prim)(u32, i32)) noexcept {
    u8* const sprite = *cursor;
    set_sprt(sprite);
    write_rgb(sprite, kPrimRgb0Offset, kMenuIconNeutralRgb, kMenuIconNeutralRgb, kMenuIconNeutralRgb);
    write_at<i16>(sprite, kPrimX0Offset, x);
    write_at<i16>(sprite, kPrimY0Offset, y);
    const u8* const entry = sprites + static_cast<usize>(icon) * kMenuIconEntryStride;
    sprite[kSprtU0Offset] = static_cast<u8>(read_at<u16>(entry, 0u));
    sprite[kSprtV0Offset] = static_cast<u8>(read_at<u16>(entry, kMenuIconVOffset));
    write_at<i16>(sprite, kSprtWOffset, read_at<i16>(entry, kMenuIconWOffset));
    write_at<i16>(sprite, kSprtHOffset, read_at<i16>(entry, kMenuIconHOffset));
    write_at<u16>(sprite, kSprtClutOffset, get_clut(0, read_at<u16>(entry, kMenuIconClutOffset)));
    gfx_add_prim(layer, static_cast<i32>(kPrimSizeSprt));
}

} // namespace bof3::domain::menu
