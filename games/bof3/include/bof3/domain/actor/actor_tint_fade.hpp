#pragma once

#include <bof3/domain/actor/actor_layout.hpp>

#include <array>

namespace bof3::domain::actor {

using AllocFadeFn = u8 (*)(u8*, i32, i32, i32, i32);
using FreeFadeFn = void (*)(u8);

inline constexpr std::array<u8, 8> kPaletteFadeCounts = {0x01u, 0x10u, 0x02u, 0x04u, 0x08u, 0x00u, 0x00u, 0x00u};
inline constexpr std::array<u8, 8> kPaletteFadeDivisors = {0x10u, 0x01u, 0x08u, 0x04u, 0x02u, 0x00u, 0x00u, 0x00u};
inline constexpr std::array<u8, 8> kPaletteFadeScales = {0x10u, 0x00u, 0x20u, 0x40u, 0x80u, 0x00u, 0x00u, 0x00u};

inline constexpr u32 kTintAllMinRaw = 0x80808000u;
inline constexpr u32 kTintAllMidRaw = 0xC0C0C000u;
inline constexpr i8 kTintMid = -0x40;
inline constexpr i8 kTintMin = -0x80;

inline void start_tint_lighten(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    write_at<u8>(current_actor, kActorFadeSlotOffset, alloc_fade(self, 0, 0, 0, 1));
    write_at<u8>(self, kActorFlagsOffset,
                 static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) | kActorFlagSemiTransparent));
    write_at<i8>(self, kActorTintROffset, kTintMid);
    write_at<i8>(self, kActorTintGOffset, kTintMid);
    write_at<i8>(self, kActorTintBOffset, kTintMid);
    write_at<u8>(self, kActorTintFlagsOffset, 1u);
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
    write_at<u8>(self, kActorVarsOffset + 1u, 1u);
}

inline void step_tint_lighten(u8* self, u8* current_actor, FreeFadeFn free_fade) {
    for (usize offset : {kActorTintROffset, kActorTintGOffset, kActorTintBOffset}) {
        const auto val = read_at<i8>(self, offset);
        if (val != kTintMin) {
            write_at<i8>(self, offset, static_cast<i8>(val - 4));
        }
    }
    if ((read_at<u32>(self, kActorTintRawOffset) & ~0xFFu) == kTintAllMinRaw) {
        free_fade(read_at<u8>(current_actor, kActorFadeSlotOffset));
        write_at<u8>(self, kActorFlagsOffset, static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) | kActorFlagHidden));
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return;
    }
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

inline void start_tint_darken(u8* self, u8* current_actor, AllocFadeFn alloc_fade) {
    write_at<u8>(current_actor, kActorFadeSlotOffset, alloc_fade(self, 0, 0, 0, 1));
    u8 flags = read_at<u8>(self, kActorFlagsOffset);
    flags = static_cast<u8>((flags | kActorFlagSemiTransparent) & ~kActorFlagHidden);
    write_at<u8>(self, kActorFlagsOffset, flags);
    write_at<u8>(self, kActorTintFlagsOffset, 1u);
    write_at<i8>(self, kActorTintROffset, kTintMin);
    write_at<i8>(self, kActorTintGOffset, kTintMin);
    write_at<i8>(self, kActorTintBOffset, kTintMin);
    write_at<u8>(self, kActorVarsOffset + 1u, 1u);
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

inline void step_tint_darken(u8* self, u8* current_actor, FreeFadeFn free_fade) {
    for (usize offset : {kActorTintROffset, kActorTintGOffset, kActorTintBOffset}) {
        const auto val = read_at<i8>(self, offset);
        if (val < kTintMid) {
            write_at<i8>(self, offset, static_cast<i8>(val + 4));
        }
    }
    if ((read_at<u32>(self, kActorTintRawOffset) & ~0xFFu) == kTintAllMidRaw) {
        free_fade(read_at<u8>(current_actor, kActorFadeSlotOffset));
        write_at<u8>(self, kActorFlagsOffset,
                     static_cast<u8>(read_at<u8>(self, kActorFlagsOffset) & ~kActorFlagSemiTransparent));
        write_at<u8>(self, kActorTintFlagsOffset, 0u);
        write_at<i8>(self, kActorTintROffset, 0);
        write_at<i8>(self, kActorTintGOffset, 0);
        write_at<i8>(self, kActorTintBOffset, 0);
        write_at<u8>(self, kActorVarsOffset + 1u, 0u);
        return;
    }
    write_at<u16>(current_actor, kActorScriptCursorOffset,
                  static_cast<u16>(read_at<u16>(current_actor, kActorScriptCursorOffset) - 1u));
}

[[nodiscard]] constexpr u8 clamp_channel(i32 value) noexcept {
    if (value < 0) {
        return 0u;
    }
    if (value >= 0x20) {
        return 0x1Fu;
    }
    return static_cast<u8>(value);
}

inline void apply_single_palette_fade(u8* fade, u16* palette_work) noexcept {
    const u8 flags = read_at<u8>(fade, kPaletteFadeFlagsOffset);
    if ((flags & kPaletteFadeActive) == 0u) {
        return;
    }
    const u8 table_index = read_at<u8>(fade, kPaletteFadeTableIndexOffset);
    if (table_index >= kPaletteFadeDivisors.size() || kPaletteFadeDivisors[table_index] == 0u) {
        return;
    }
    const u8 divisor = kPaletteFadeDivisors[table_index];
    const u8 saved = read_at<u8>(fade, kPaletteFadeSavedByteOffset);
    const u8 cell = read_at<u8>(fade, kPaletteFadeCellIndexOffset);
    const u8 scale = kPaletteFadeScales[table_index];
    const usize src_bank = saved / divisor;
    const usize dst_bank = cell / divisor;
    const auto src_cell = static_cast<usize>(scale * static_cast<u8>(saved % divisor));
    const auto dst_cell = static_cast<usize>(scale * static_cast<u8>(cell % divisor));
    const auto count = static_cast<u16>(kPaletteFadeCounts[table_index] << 4);
    const auto off_r = read_at<i8>(fade, kPaletteFadeROffset);
    const auto off_g = read_at<i8>(fade, kPaletteFadeGOffset);
    const auto off_b = read_at<i8>(fade, kPaletteFadeBOffset);

    const u16* src = palette_work + src_bank * 256u;
    u16* dst = palette_work + dst_bank * 256u;
    for (u16 j = 0u; j < count; ++j) {
        if (j == 0u) {
            dst[dst_cell] = 0u;
            continue;
        }
        const u16 color = src[src_cell + j];
        const u16 high = (flags & 0x02u) != 0u ? 1u : static_cast<u16>(color >> 15);
        const u16 r = clamp_channel(static_cast<i32>(color & 0x1Fu) + off_r);
        const u16 g = clamp_channel(static_cast<i32>((color >> 5) & 0x1Fu) + off_g);
        const u16 b = clamp_channel(static_cast<i32>((color >> 10) & 0x1Fu) + off_b);
        dst[dst_cell + j] = static_cast<u16>(r | (high << 15) | (b << 10) | (g << 5));
    }

    if ((flags & 0x40u) != 0u) {
        write_at<u8>(fade, kPaletteFadeFlagsOffset, static_cast<u8>(flags & ~0x40u));
        u8* target = read_at<u8*>(fade, kPaletteFadeTargetOffset);
        write_at<u8>(target, kPaletteOwnerSavedByteOffset, cell);
        if ((flags & 0x80u) != 0u) {
            const u8 tflags = read_at<u8>(target, kPaletteOwnerFlagsOffset);
            write_at<u8>(target, kPaletteOwnerFlagsOffset, static_cast<u8>(tflags | 0x04u));
        }
    }
}

inline void apply_all_palette_fades(u8* fades, u16* palette_work, u8& palette_pending) noexcept {
    for (usize i = 0u; i < kPaletteFadeCount; ++i) {
        u8* fade = fades + i * kPaletteFadeStride;
        if ((read_at<u8>(fade, kPaletteFadeFlagsOffset) & kPaletteFadeActive) != 0u) {
            apply_single_palette_fade(fade, palette_work);
            palette_pending = 1u;
        }
    }
}

} // namespace bof3::domain::actor
