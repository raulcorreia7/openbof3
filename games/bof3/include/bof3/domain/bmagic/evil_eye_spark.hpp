#pragma once

#include <bof3/domain/memory_io.hpp>

namespace bof3::domain::bmagic {

inline constexpr usize kPolyFt4X0Offset = 0x0Cu;
inline constexpr usize kPolyFt4U0Offset = 0x10u;
inline constexpr usize kPolyFt4ClutOffset = 0x12u;
inline constexpr usize kPolyFt4X1Offset = 0x14u;
inline constexpr usize kPolyFt4U1Offset = 0x18u;
inline constexpr usize kPolyFt4TpageOffset = 0x1Au;
inline constexpr usize kPolyFt4X2Offset = 0x1Cu;
inline constexpr usize kPolyFt4U2Offset = 0x20u;
inline constexpr usize kPolyFt4X3Offset = 0x24u;
inline constexpr usize kPolyFt4U3Offset = 0x28u;

inline constexpr usize kMemberFlagsOffset = 0x00u;
inline constexpr usize kMemberStepOffset = 0x02u;
inline constexpr usize kMemberArgCountOffset = 0x09u;
inline constexpr usize kMemberTimerOffset = 0x0Au;
inline constexpr usize kMemberScreenXOffset = 0x2Eu;
inline constexpr usize kMemberScreenYOffset = 0x30u;
inline constexpr usize kMemberPosXOffset = 0x34u;
inline constexpr usize kMemberPosYOffset = 0x38u;
inline constexpr usize kMemberTintROffset = 0x6Du;
inline constexpr usize kMemberTintGOffset = 0x6Eu;
inline constexpr usize kMemberTintBOffset = 0x6Fu;

inline constexpr usize kEvilGrowDoneCount = 0x10u;
inline constexpr usize kEvilInitTimer = 16u;
inline constexpr usize kEvilStepCount = 4u;
inline constexpr u16 kEvilTpageX = 320u;
inline constexpr u16 kEvilQuadTpageX = 832u;
inline constexpr u16 kEvilTpageY = 256u;
inline constexpr u16 kEvilClutX = 32u;
inline constexpr u16 kEvilClutY = 506u;
inline constexpr u8 kEvilQuadU0 = 128u;
inline constexpr u8 kEvilQuadV0 = 32u;
inline constexpr u8 kEvilQuadU1 = 160u;
inline constexpr u8 kEvilQuadV1 = 64u;
inline constexpr i32 kQuadAngle0 = 512;
inline constexpr i32 kQuadAngle1 = 1536;
inline constexpr i32 kQuadAngle2 = 3584;
inline constexpr i32 kQuadAngle3 = 2560;
inline constexpr i32 kEvilCellLayerOffset = 2;
inline constexpr i32 kEvilBlendMode = 2;
inline constexpr i32 kEvilRadiusScale = 2;
inline constexpr usize kEvilScratchROffset = 10u;
inline constexpr usize kEvilScratchGOffset = 12u;
inline constexpr usize kEvilScratchBOffset = 14u;
inline constexpr i16 kEvilStartYOffset = 8;
inline constexpr i32 kEvilTintRandMask = 3;
inline constexpr u8 kEvilGrowStep = 4u;
inline constexpr i16 kEvilFadeRiseStep = 2;
inline constexpr u8 kEvilActiveBit = 1u;

struct EvilEyeOps {
    u8* (*get_self)() = nullptr;
    u8** cursor = nullptr;
    u8* (*get_scratch)() = nullptr;
    const StepCallback* step_handlers = nullptr;
    void (*project_range)() = nullptr;
    i32 (*rand_fn)() = nullptr;
    void (*dec_battler_timer)() = nullptr;
    void (*effect_reset)() = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_semi_trans)(void* prim, i32 abe) = nullptr;
    void (*cell_add_prim)(i32 x, i32 y, i32 offset, i32 size) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
    u16 (*get_clut)(i32 x, i32 y) = nullptr;
    i32 (*rcos_fn)(i32 angle) = nullptr;
    i32 (*rsin_fn)(i32 angle) = nullptr;
};

inline void draw_evil_eye_spark(const EvilEyeOps& ops) noexcept {
    u8* const self = ops.get_self();
    ops.set_draw_mode(*ops.cursor, 0, 1, ops.get_tpage(0, kEvilBlendMode, kEvilTpageX, kEvilTpageY), nullptr);
    const i32 pos_x = read_at<i32>(self, kMemberPosXOffset);
    const i32 pos_y = read_at<i32>(self, kMemberPosYOffset);
    ops.cell_add_prim(pos_x, pos_y, kEvilCellLayerOffset, static_cast<i32>(kPrimSizeDrMode));

    u8* const scratch = ops.get_scratch();
    const i16 radius = static_cast<i16>(static_cast<i32>(self[kMemberArgCountOffset]) * kEvilRadiusScale);
    write_at<i16>(scratch, 0u, radius);

    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_semi_trans(prim, 1);

    const i16 sx = read_at<i16>(self, kMemberScreenXOffset);
    const i16 sy = read_at<i16>(self, kMemberScreenYOffset);
    write_xy(prim, kPolyFt4X0Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle0), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle0), radius)));
    write_xy(prim, kPolyFt4X1Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle1), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle1), radius)));
    write_xy(prim, kPolyFt4X2Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle2), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle2), radius)));
    write_xy(prim, kPolyFt4X3Offset, static_cast<i16>(sx + fixed_mul_q12(ops.rcos_fn(kQuadAngle3), radius)),
             static_cast<i16>(sy + fixed_mul_q12(ops.rsin_fn(kQuadAngle3), radius)));

    write_at<u16>(prim, kPolyFt4TpageOffset, ops.get_tpage(0, kEvilBlendMode, kEvilQuadTpageX, kEvilTpageY));
    write_at<u16>(prim, kPolyFt4ClutOffset, ops.get_clut(kEvilClutX, kEvilClutY));
    write_uv(prim, kPolyFt4U0Offset, kEvilQuadU0, kEvilQuadV0);
    write_uv(prim, kPolyFt4U1Offset, kEvilQuadU1, kEvilQuadV0);
    write_uv(prim, kPolyFt4U2Offset, kEvilQuadU0, kEvilQuadV1);
    write_uv(prim, kPolyFt4U3Offset, kEvilQuadU1, kEvilQuadV1);

    const i16 timer = static_cast<i16>(self[kMemberTimerOffset]);
    const i16 r = static_cast<i16>(timer * static_cast<i8>(self[kMemberTintROffset]));
    const i16 g = static_cast<i16>(timer * static_cast<i8>(self[kMemberTintGOffset]));
    const i16 b = static_cast<i16>(timer * static_cast<i8>(self[kMemberTintBOffset]));
    write_at<i16>(scratch, kEvilScratchROffset, r);
    write_at<i16>(scratch, kEvilScratchGOffset, g);
    write_at<i16>(scratch, kEvilScratchBOffset, b);
    write_rgb(prim, kPrimRgb0Offset, static_cast<u8>(r), static_cast<u8>(g), static_cast<u8>(b));
    ops.cell_add_prim(pos_x, pos_y, kEvilCellLayerOffset, static_cast<i32>(kPrimSizePolyFt4));
}

inline void update_evil_eye_spark(const EvilEyeOps& ops) noexcept {
    const u8 step = ops.get_self()[kMemberStepOffset];
    if (step < kEvilStepCount) {
        ops.step_handlers[step]();
    }
    if ((ops.get_self()[kMemberFlagsOffset] & kEvilActiveBit) != 0u) {
        draw_evil_eye_spark(ops);
    }
}

inline void start_evil_eye_spark(const EvilEyeOps& ops) noexcept {
    ops.project_range();
    u8* const self = ops.get_self();
    write_at<i16>(self, kMemberScreenYOffset,
                  static_cast<i16>(read_at<i16>(self, kMemberScreenYOffset) + kEvilStartYOffset));
    self[kMemberTintROffset] = static_cast<u8>((ops.rand_fn() & kEvilTintRandMask) + 1);
    self[kMemberTintGOffset] = static_cast<u8>((ops.rand_fn() & kEvilTintRandMask) + 1);
    self[kMemberTintBOffset] = static_cast<u8>((ops.rand_fn() & kEvilTintRandMask) + 1);
    self[kMemberArgCountOffset] = 0u;
    self[kMemberTimerOffset] = static_cast<u8>(kEvilInitTimer);
    self[kMemberStepOffset] = static_cast<u8>(self[kMemberStepOffset] + 1u);
}

inline void grow_evil_eye_spark(const EvilEyeOps& ops) noexcept {
    ops.rand_fn();
    u8* const self = ops.get_self();
    write_at<i16>(self, kMemberScreenXOffset, static_cast<i16>(read_at<i16>(self, kMemberScreenXOffset) - 1));
    u8* const next = ops.get_self();
    next[kMemberArgCountOffset] = static_cast<u8>(next[kMemberArgCountOffset] + kEvilGrowStep);
    write_at<i16>(next, kMemberScreenYOffset, static_cast<i16>(read_at<i16>(next, kMemberScreenYOffset) - 1));
    u8* const state = ops.get_self();
    if (state[kMemberArgCountOffset] == kEvilGrowDoneCount) {
        state[kMemberStepOffset] = static_cast<u8>(state[kMemberStepOffset] + 1u);
    }
}

inline void fade_evil_eye_spark(const EvilEyeOps& ops) noexcept {
    u8* const self = ops.get_self();
    write_at<i16>(self, kMemberScreenYOffset,
                  static_cast<i16>(read_at<i16>(self, kMemberScreenYOffset) - kEvilFadeRiseStep));
    self[kMemberArgCountOffset] = static_cast<u8>(self[kMemberArgCountOffset] + 1u);
    ops.rand_fn();
    u8* const next = ops.get_self();
    write_at<i16>(next, kMemberScreenXOffset, static_cast<i16>(read_at<i16>(next, kMemberScreenXOffset) - 1));
    u8* const state = ops.get_self();
    const u8 timer = static_cast<u8>(state[kMemberTimerOffset] - 1u);
    state[kMemberTimerOffset] = timer;
    if (timer == 0u) {
        ops.dec_battler_timer();
        ops.effect_reset();
    }
}

} // namespace bof3::domain::bmagic
