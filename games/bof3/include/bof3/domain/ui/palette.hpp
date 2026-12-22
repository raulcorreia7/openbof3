#pragma once

#include <bof3/domain/ui/memory_layout.hpp>

#include <array>
#include <cstring>

namespace bof3::domain::ui {

using FindCellFn = u8 (*)(u8);
using LoadImageFn = void (*)(void*, u32*);
using MarkCellsFn = u8 (*)(u8, u8, u8);

inline constexpr usize kActorSpriteSectionOffset = 0x50u;
inline constexpr usize kCharSpriteSectionPaletteOffset = 0x04u;

inline constexpr usize kPaletteFadeStride = 0x10u;
inline constexpr usize kPaletteFadeFlagsOffset = 0x00u;
inline constexpr usize kPaletteFadeSavedByteOffset = 0x01u;
inline constexpr usize kPaletteFadeROffset = 0x02u;
inline constexpr usize kPaletteFadeGOffset = 0x03u;
inline constexpr usize kPaletteFadeBOffset = 0x04u;
inline constexpr usize kPaletteFadeTableIndexOffset = 0x05u;
inline constexpr usize kPaletteFadeCellIndexOffset = 0x06u;
inline constexpr usize kPaletteFadeTargetOffset = 0x08u;

inline constexpr usize kPaletteOwnerFlagsOffset = 0x24u;
inline constexpr usize kPaletteOwnerSavedByteOffset = 0x27u;
inline constexpr usize kPaletteOwnerTypeOffset = 0x28u;

inline constexpr usize kPaletteAnimStride = 0x20u;
inline constexpr usize kPaletteAnimFlagsOffset = 0x00u;
inline constexpr usize kPaletteAnimOwnerOffset = 0x18u;

// Hardware VRAM / PS1 palette layout constants (retail parity).
inline constexpr usize kPaletteFadeCount = 32u;
inline constexpr usize kPaletteAnimCount = 8u;
inline constexpr usize kPaletteMapRows = 4u;
inline constexpr usize kPaletteMapCols = 16u;
inline constexpr usize kAreaPaletteRows = 32u;
inline constexpr usize kAreaPaletteColors = 256u;
inline constexpr usize kAreaPaletteRowBytes = 512u;
inline constexpr usize kAreaPaletteWorkStride = 0x4000u;
inline constexpr usize kActorPaletteColors = 32u;

inline constexpr u32 kAreaPaletteArenaAddr = 0x80033800u;
inline constexpr u32 kAreaPaletteWorkAddr = 0x80037800u;

inline constexpr u8 kPaletteFadeActive = 0x01u;
inline constexpr u8 kPaletteFadeLocked = 0x80u;
inline constexpr u8 kPaletteOwnerLockFlag = 0x04u;
inline constexpr u8 kPaletteFadeBaseFlags = 0x41u;
inline constexpr u8 kPaletteSlotNone = 0xFFu;

enum class PaletteType : u8 {
    Cell = 0u,
    Row = 1u,
    Cells2 = 2u,
    Cells4 = 3u,
    Cells8 = 4u,
};

inline void load_actor_palette(const u8* self, u8* dest, i32 field, u8& pending) noexcept {
    const auto* section = read_at<const u8*>(self, kActorSpriteSectionOffset);
    const u8* table = section + read_at<u32>(section, kCharSpriteSectionPaletteOffset);
    const u8* src = table + read_at<u32>(table, static_cast<usize>(field & 0xFF) * 4u);
    u8* second = dest + kAreaPaletteWorkStride;
    for (usize i = 0u; i < kActorPaletteColors; ++i) {
        const u16 color = read_at<u16>(src, i * 2u);
        write_at<u16>(dest, i * 2u, color);
        write_at<u16>(second, i * 2u, color);
    }
    pending = 1u;
}

inline void upload_palette(u8& pending, HostPtrFn host_ptr, LoadImageFn load_image) {
    if (pending == 0u) {
        return;
    }
    std::array<i16, 4u> rect{0, kStagePaletteY, static_cast<i16>(kAreaPaletteColors),
                             static_cast<i16>(kAreaPaletteRows)};
    load_image(rect.data(), static_cast<u32*>(host_ptr(kAreaPaletteWorkAddr)));
    pending = 0u;
}

inline void reset_palette_arena(HostPtrFn host_ptr) noexcept {
    auto* arena = static_cast<u8*>(host_ptr(kAreaPaletteArenaAddr));
    auto* dest = static_cast<u8*>(host_ptr(kAreaPaletteWorkAddr));
    for (usize row = kAreaPaletteRows - 4u; row < kAreaPaletteRows; ++row) {
        std::memset(arena + row * kAreaPaletteRowBytes, 0, kAreaPaletteRowBytes);
    }
    std::memcpy(dest, arena, kAreaPaletteRows * kAreaPaletteRowBytes);
}

inline void copy_palette_row(i32 slot, u8& pending, HostPtrFn host_ptr) noexcept {
    const auto* src = static_cast<const u8*>(host_ptr(kAreaPaletteArenaAddr));
    auto* dst = static_cast<u8*>(host_ptr(kAreaPaletteWorkAddr));
    const usize byte_off = static_cast<usize>(slot & 0xFF) * kAreaPaletteRowBytes;
    std::memcpy(dst + byte_off, src + byte_off, kAreaPaletteRowBytes);
    pending = 1u;
}

inline void reset_palette_fades(u8* fades, u8* palette_cells) noexcept {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        write_at<u8>(fades + i * kPaletteFadeStride, kPaletteFadeFlagsOffset, 0u);
    }
    std::memset(palette_cells, kPaletteSlotNone, kPaletteMapRows * kPaletteMapCols);
}

inline void free_palette_slot(u8* anims, i32 slot) noexcept {
    u8* entry = anims + static_cast<usize>(slot & 0xFF) * kPaletteAnimStride;
    if ((read_at<u8>(entry, kPaletteAnimFlagsOffset) & kPaletteFadeActive) != 0u) {
        write_at<u8>(entry, kPaletteAnimFlagsOffset, 0u);
    }
}

inline void free_palette_slot_by_owner(u8* anims, const void* owner) noexcept {
    for (usize i = 0u; i < kPaletteAnimCount; ++i) {
        const auto* key = read_at<const void*>(anims + i * kPaletteAnimStride, kPaletteAnimOwnerOffset);
        if (key == owner) {
            free_palette_slot(anims, static_cast<i32>(i));
        }
    }
}

inline void free_all_palette_slots(u8* anims) noexcept {
    for (usize i = 0u; i < kPaletteAnimCount; ++i) {
        free_palette_slot(anims, static_cast<i32>(i));
    }
}

[[nodiscard]] inline usize palette_span_for_mode(PaletteType mode) noexcept {
    switch (mode) {
    case PaletteType::Row:
        return 16u;
    case PaletteType::Cells8:
        return 8u;
    case PaletteType::Cells4:
        return 4u;
    case PaletteType::Cells2:
        return 2u;
    case PaletteType::Cell:
        return 1u;
    default:
        return 0u;
    }
}

[[nodiscard]] inline u8 mark_palette_cells(u8* palette_cells, const u8* scratchpad, u8 mode, u8 value, u8 search,
                                           FindCellFn find_free, FindCellFn find_used) {
    const u8 result = search != 0u ? find_free(mode) : find_used(value);
    const u8 fill = search != 0u ? value : kPaletteSlotNone;
    if (result == kPaletteSlotNone) {
        return result;
    }
    const usize row = scratchpad[0];
    const usize col = scratchpad[1];
    const usize span = palette_span_for_mode(static_cast<PaletteType>(mode));
    std::memset(palette_cells + row * kPaletteMapCols + col, fill, span);
    return result;
}

[[nodiscard]] inline i32 allocate_palette_fade(u8* fades, u8* owner, i32 r, i32 g, i32 b, i32 fade_flags,
                                               MarkCellsFn mark_cells) {
    const auto base_flags = static_cast<u8>(fade_flags * 2 + kPaletteFadeBaseFlags);
    const u8 type = read_at<u8>(owner, kPaletteOwnerTypeOffset);
    const bool lock = (type == static_cast<u8>(PaletteType::Cell)) &&
                      (read_at<u8>(owner, kPaletteOwnerFlagsOffset) & kPaletteOwnerLockFlag) == 0u;
    for (usize slot = 0u; slot < kPaletteFadeCount; ++slot) {
        u8* entry = fades + slot * kPaletteFadeStride;
        if ((read_at<u8>(entry, kPaletteFadeFlagsOffset) & kPaletteFadeActive) != 0u) {
            continue;
        }
        write_at<u8>(entry, kPaletteFadeFlagsOffset,
                     lock ? static_cast<u8>(base_flags | kPaletteFadeLocked) : base_flags);
        const auto slot_u8 = static_cast<u8>(slot);
        write_at<u8>(entry, kPaletteFadeCellIndexOffset, mark_cells(type, slot_u8, 1u));
        write_at<u8>(entry, kPaletteFadeSavedByteOffset, read_at<u8>(owner, kPaletteOwnerSavedByteOffset));
        write_at<u8*>(entry, kPaletteFadeTargetOffset, owner);
        write_at<i8>(entry, kPaletteFadeROffset, static_cast<i8>(r));
        write_at<i8>(entry, kPaletteFadeGOffset, static_cast<i8>(g));
        write_at<i8>(entry, kPaletteFadeBOffset, static_cast<i8>(b));
        write_at<u8>(entry, kPaletteFadeTableIndexOffset, type);
        return static_cast<i32>(slot_u8);
    }
    return kPaletteSlotNone;
}

inline void free_palette_fade(u8* fades, u8 index, MarkCellsFn mark_cells) {
    u8* entry = fades + static_cast<usize>(index) * kPaletteFadeStride;
    const u8 flags = read_at<u8>(entry, kPaletteFadeFlagsOffset);
    if ((flags & kPaletteFadeActive) == 0u) {
        return;
    }
    auto* target = read_at<u8*>(entry, kPaletteFadeTargetOffset);
    if ((flags & kPaletteFadeLocked) != 0u) {
        write_at<u8>(target, kPaletteOwnerFlagsOffset,
                     static_cast<u8>(read_at<u8>(target, kPaletteOwnerFlagsOffset) & ~kPaletteOwnerLockFlag));
    }
    const u8 saved = read_at<u8>(entry, kPaletteFadeSavedByteOffset);
    write_at<u8>(entry, kPaletteFadeFlagsOffset, 0u);
    write_at<u8>(target, kPaletteOwnerSavedByteOffset, saved);
    (void)mark_cells(read_at<u8>(entry, kPaletteFadeTableIndexOffset), index, 0u);
}

inline void free_palette_fade_by_target(u8* fades, const void* owner, MarkCellsFn mark_cells) {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        const auto* target = read_at<const void*>(fades + i * kPaletteFadeStride, kPaletteFadeTargetOffset);
        if (target == owner) {
            free_palette_fade(fades, static_cast<u8>(i), mark_cells);
        }
    }
}

} // namespace bof3::domain::ui
