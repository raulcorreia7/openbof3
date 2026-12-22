#pragma once

#include <bof3/domain/actor/actor_layout.hpp>
#include <bof3/domain/actor/actor_pool.hpp>

namespace bof3::domain::actor {

using GuestAddrFn = u32 (*)(const void* ptr);
using RotTransFn = void (*)(void* svector, void* vector, i32* flag);
using RotMatrixFn = void* (*)(void* svector, void* matrix);

inline constexpr i16 kAreaCellOrigin = 0x4000;
inline constexpr usize kPaletteSemiTransEntries = 31u;
inline constexpr usize kPaletteRowShift = 5u;
inline constexpr usize kPaletteClearIndex = 0x1Fu;
inline constexpr u16 kPSXColorStpBit = 0x8000u;
inline constexpr u8 kGfxTransferCapacity = 20u;
inline constexpr usize kGfxTransferDestYOffset = 20u;
inline constexpr u8 kSheetPageSplitThreshold = 16u;
inline constexpr usize kMatrixTranslationOffset = 0x14u;
inline constexpr u8 kActorActiveFlagForceLayer4 = 0x10u;
inline constexpr u8 kActorRangeFlagForceLayer6 = 0x20u;

struct TransferState {
    u8* count = nullptr;
    u16* dest_params = nullptr;
    u32* sources = nullptr;
    GuestAddrFn guest_addr = nullptr;
};

inline void build_transform_matrix(const u8* self, u8* matrix, RotTransFn rot_trans, RotMatrixFn rot_matrix) {
    ShortVector vertex{
        .vx = static_cast<i16>(static_cast<i16>(read_at<i32>(self, kActorPosXOffset) >> 9) - kAreaCellOrigin),
        .vy = static_cast<i16>(static_cast<i16>(read_at<i32>(self, kActorPosYOffset) >> 9) - kAreaCellOrigin),
        .vz = static_cast<i16>(-static_cast<i32>(read_at<i16>(self, kActorPosZIntOffset)) / 2),
    };
    ShortVector rotation{
        .vx = static_cast<i16>(read_at<i32>(self, kActorAngleXOffset)),
        .vy = static_cast<i16>(read_at<i32>(self, kActorAngleYOffset)),
        .vz = static_cast<i16>(read_at<i32>(self, kActorAngleZOffset)),
    };
    i32 flag = 0;
    rot_trans(&vertex, matrix + kMatrixTranslationOffset, &flag);
    (void)rot_matrix(&rotation, matrix);
}

inline void project_for_draw(u8* self, u8 area_draw_mode, VoidFn project_visible) {
    u8 state = area_draw_mode;
    if ((self[kActorActiveFlagsOffset] & kActorActiveFlagForceLayer4) != 0u) {
        state = 4u;
    } else if ((read_at<const u8*>(self, kActorRange54TableOffset)[3] & kActorRangeFlagForceLayer6) != 0u) {
        state = 6u;
    }
    self[kActorDrawLayerOffset] = state;
    project_visible();
}

inline void set_semi_transparent(u16* palette_mirror, SelfPtrFn get_self, u8* palette_pending) noexcept {
    const u8* self = get_self();
    const auto row = static_cast<usize>(self[kActorSlotVar2Offset]);
    for (usize i = 0u; i < kPaletteSemiTransEntries; ++i) {
        const usize idx = (row << kPaletteRowShift) + i;
        palette_mirror[idx] = static_cast<u16>(palette_mirror[idx] | kPSXColorStpBit);
    }
    u8* updated_self = get_self();
    updated_self[kActorFlagsOffset] = static_cast<u8>(updated_self[kActorFlagsOffset] | kActorFlagSemiTransparent);
    const auto clear_row = static_cast<usize>(get_self()[kActorSlotVar2Offset]);
    *palette_pending = 1u;
    palette_mirror[(clear_row << kPaletteRowShift) + kPaletteClearIndex] = 0u;
}

inline void select_sprite(SelfPtrFn get_self, u32 record_index, const TransferState& transfer) {
    u8* self = get_self();
    u8* header = read_at<u8*>(self, kActorSpriteSectionOffset);
    u8* base0 = header + read_at<i32>(header, 0x00u);
    u8* base8 = header + read_at<i32>(header, 0x08u);
    const u8* entry = header + read_at<i32>(header, 0x0Cu) + (static_cast<usize>(record_index & 0xFFu) * 3u);

    if ((self[kActorFlagsOffset] & kActorFlagSkipPaletteStage) == 0u && *transfer.count < kGfxTransferCapacity) {
        const auto idx = static_cast<usize>(*transfer.count);
        const u8 level = self[kActorSheetPageOffset];
        if (level > kSheetPageSplitThreshold) {
            transfer.dest_params[idx] = static_cast<u16>((level - 0x10u) << 6u);
            transfer.dest_params[kGfxTransferDestYOffset + idx] = static_cast<u16>(self[kActorSheetRowOffset] + 0x100u);
        } else {
            transfer.dest_params[idx] = static_cast<u16>(level << 6u);
            transfer.dest_params[kGfxTransferDestYOffset + idx] = static_cast<u16>(self[kActorSheetRowOffset]);
        }
        const u32 src_offset = read_at<u32>(base0, static_cast<usize>(entry[0]) * sizeof(u32));
        transfer.sources[idx] = transfer.guest_addr(base0 + src_offset);
        *transfer.count = static_cast<u8>(idx + 1u);
    }

    get_self()[kActorMirrorOffset] = entry[2];
    const u16 script_offset = read_at<u16>(base8, static_cast<usize>(entry[1]) * sizeof(u16));
    write_at<u8*>(get_self(), kActorScriptOffset, base8 + script_offset);
}

inline void start_screen_sprite(u8* self, const u8* scripts, i32 (*select_scene)(i32), void (*select_script)(i32)) {
    select_scene(0x18);
    self[kActorScaleFlagOffset] = 0u;
    self[kActorActiveFlagsOffset] = 0u;
    self[kActorMirrorOffset] = 0u;
    self[kActorDrawLayerOffset] = 2u;
    const auto sx = static_cast<i16>(read_at<i16>(self, kActorScreenXOffset) + read_at<i32>(self, kActorVelXOffset));
    const auto sy = static_cast<i16>(read_at<u16>(self, kActorScreenYOffset) - read_at<i32>(self, kActorVelYOffset));
    write_at<i16>(self, kActorScreenXOffset, sx);
    write_at<i16>(self, kActorScreenYOffset, sy);
    if (self[kActorVarsOffset + 3u] == 3u) {
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] | kActorFlagSemiTransparent);
        self[kActorTintFlagsOffset] = 1u;
        self[kActorTintROffset] = static_cast<u8>(-8);
        self[kActorTintGOffset] = static_cast<u8>(-8);
        self[kActorTintBOffset] = static_cast<u8>(-8);
        self[kActorTimerOffset] = 20u;
    } else {
        self[kActorTintFlagsOffset] = 0u;
        self[kActorTintROffset] = 0u;
        self[kActorTintGOffset] = 0u;
        self[kActorTintBOffset] = 0u;
        self[kActorTimerOffset] = 16u;
    }
    select_script(scripts[self[kActorVarsOffset + 3u]]);
    self[kActorModeOffset] = 1u;
}

inline void fade_screen_sprite(u8* self, VoidFn anim_step_loop, VoidFn add_actor, VoidFn add_grid_actor) {
    self[kActorTimerOffset] = static_cast<u8>(self[kActorTimerOffset] - 1u);
    if (self[kActorTimerOffset] == 0u) {
        self[kActorModeOffset] = static_cast<u8>(self[kActorModeOffset] + 1u);
        return;
    }
    self[kActorTintROffset] = static_cast<u8>(self[kActorTintROffset] - 6u);
    self[kActorTintGOffset] = static_cast<u8>(self[kActorTintGOffset] - 6u);
    self[kActorTintBOffset] = static_cast<u8>(self[kActorTintBOffset] - 6u);
    anim_step_loop();
    if (self[kActorVarsOffset + 2u] == 6u) {
        if ((self[kActorTimerOffset] & 1u) != 0u) {
            write_at<i16>(self, kActorScreenYOffset, static_cast<i16>(read_at<i16>(self, kActorScreenYOffset) + 1));
        }
        add_actor();
    } else {
        if ((self[kActorTimerOffset] & 1u) != 0u) {
            write_at<i32>(self, kActorVelYOffset, read_at<i32>(self, kActorVelYOffset) - 1);
        }
        add_grid_actor();
    }
}

} // namespace bof3::domain::actor
