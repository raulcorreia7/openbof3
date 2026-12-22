#pragma once

#include <bof3/types.hpp>

#include <cstdlib>
#include <cstring>

namespace bof3::area_overlay_ops {

// Verified LP64 PSX primitive sizes and field offsets.
inline constexpr usize kPrimSizeDrMode = 0x10u;
inline constexpr usize kPrimSizePolyG3 = 0x20u;
inline constexpr usize kPrimSizePolyFt4 = 0x2Cu;

inline constexpr usize kPrimRgb0Offset = 0x08u;
inline constexpr usize kPrimCodeOffset = 0x0Bu;
inline constexpr usize kPolyG3X0Offset = 0x0Cu;
inline constexpr usize kPolyG3Y0Offset = 0x0Eu;
inline constexpr usize kPolyG3R1Offset = 0x10u;
inline constexpr usize kPolyG3X1Offset = 0x14u;
inline constexpr usize kPolyG3Y1Offset = 0x16u;
inline constexpr usize kPolyG3R2Offset = 0x18u;
inline constexpr usize kPolyG3X2Offset = 0x1Cu;
inline constexpr usize kPolyG3Y2Offset = 0x1Eu;
inline constexpr usize kPolyFt4X0Offset = 0x0Cu;
inline constexpr usize kPolyFt4X1Offset = 0x14u;
inline constexpr usize kPolyFt4X2Offset = 0x1Cu;
inline constexpr usize kPolyFt4X3Offset = 0x24u;

// Verified LP64 Actor offsets.
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorCounterOffset = 0x0Au;
inline constexpr usize kActorParamOffset = 0x0Bu;
inline constexpr usize kActorVelXOffset = 0x0Cu;
inline constexpr usize kActorVelYOffset = 0x10u;
inline constexpr usize kActorVelZOffset = 0x14u;
inline constexpr usize kActorGravityOffset = 0x20u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorSortKeyOffset = 0x32u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;

inline constexpr usize kPartyFieldSlideCounterOffset = 0x132u;
inline constexpr usize kSpawnSlotPosOffset = 0x04u;
inline constexpr usize kSpawnSlotRadiusOffset = 0x14u;
inline constexpr usize kSpawnSlotCoreShadeOffset = 0x16u;
inline constexpr usize kSpawnSlotRimShadeOffset = 0x17u;

inline constexpr u32 kGfxLayerEffectFront = 2u;
inline constexpr u32 kGfxLayerFieldScene = 6u;
inline constexpr u16 kTpageDepth4Bit = 0u;
inline constexpr u16 kTpageDepth8Bit = 1u;
inline constexpr u16 kTpageAbrHalf = 0u;
inline constexpr u16 kTpageAbrAdd = 1u;
inline constexpr u16 kFontTpageX = 960u;
inline constexpr u16 kFontTpageY = 0u;
inline constexpr u16 kColorFanTpageX = 0x2C0u;
inline constexpr u16 kColorFanTpageY = 0x100u;
inline constexpr u16 kFloorQuadTpageX = 320u;
inline constexpr u16 kFloorQuadTpageY = 256u;

inline constexpr u8 kAreaDrawBannerMask = 0x1Bu;
inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kFacingUpLeft = 0u;
inline constexpr u16 kAreaSeDoorOpen = 0x200u;
inline constexpr u16 kAreaSeSlideDone = 0x201u;
inline constexpr u16 kSceneRecordArea016 = 0x0Fu;
inline constexpr u16 kSceneRecordArea033 = 0x0Fu;
inline constexpr u16 kSceneRecordArea104 = 0x158u;
inline constexpr u16 kSceneRecordArea121 = 0x158u;
inline constexpr u16 kArea168ScreenStep = 0x10u;
inline constexpr i16 kArea168ScreenThreshold = 0x80;
inline constexpr u32 kArea160FloorSpriteWord = 0x150010Fu;
inline constexpr u32 kArea147FloorPartWord = 0x1450u << 16;
inline constexpr i16 kArea147TopZOffset = 0x180;
inline constexpr i16 kArea147ExtraZOffset = 0x140;
inline constexpr i16 kArea168InitZOffset = 0x180;
inline constexpr i16 kFloorQuadCoordOrigin = 0x80;
inline constexpr i16 kFloorQuadHalfBias = 0x40;
inline constexpr i32 kCoordUnit = 0x10000;
inline constexpr i32 kCoordHalf = 0x8000;
inline constexpr i32 kCoordTwoUnits = 0x20000;
inline constexpr i32 kFanSegments = 32;
inline constexpr u16 kFanAngleStep = 128u;
inline constexpr u16 kFullTurn = 4096u;
inline constexpr i16 kBannerRightOffset = 0x80;
inline constexpr i16 kBannerTextOffset = 4;
inline constexpr i32 kBannerTextMaxLength = 0xFF;
inline constexpr u8 kBannerLeftSprite = 4u;
inline constexpr u8 kBannerRightSprite = 5u;
inline constexpr i32 kHopVelXNumerator = 0x20000;
inline constexpr i32 kHopVelYNumerator = -0x18000;
inline constexpr i32 kHopVelZ = 0x4200;
inline constexpr u8 kHopFinalCounter = 0x0Eu;
inline constexpr u8 kHopParamValue = 3u;
inline constexpr u8 kHopStepFlag = 1u;

struct Vec2i16 {
    i16 x = 0;
    i16 y = 0;
};

struct SVector {
    i16 x = 0;
    i16 y = 0;
    i16 z = 0;
    i16 pad = 0;
};

struct PrimOps {
    u8** cursor = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_g3)(void* prim) = nullptr;
    void (*set_poly_ft4)(void* prim) = nullptr;
    void (*set_semi_trans)(void* prim, i32 abe) = nullptr;
    void (*set_shade_tex)(void* prim, i32 tge) = nullptr;
    void (*gfx_add_prim)(u32 layer, i32 size) = nullptr;
    void (*cell_add_prim)(i32 x, i32 y, i32 offset, i32 size) = nullptr;
    void (*apply_tile_to_quad)(u32 tile, void* prim, i32 lit) = nullptr;
    i32 (*height_sample)(i32 x, i32 y) = nullptr;
    void (*rot_trans_pers4)(SVector* v0, SVector* v1, SVector* v2, SVector* v3, i32* p0, i32* p1, i32* p2, i32* p3,
                            i32* depth, i32* flag) = nullptr;
    i32 (*rcos_fn)(i32 angle) = nullptr;
    i32 (*rsin_fn)(i32 angle) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
    void (*project_world_point)(void* pos, const u16* size, u16* scale) = nullptr;
    void (*camera_project_point)(i32* pos, Vec2i16* screen) = nullptr;
    void (*camera_set_matrix)(void* matrix) = nullptr;
};

struct FloorPairParams {
    i16 top_z = 0;
    i16 extra_z = 0;
    i32 layer_arg = 0;
    const u8* scale_src = nullptr;
    const u8* extra_quads_bytes = nullptr;
    u32 base_tile_word = 0;
    bool use_extra_z = false;
};

struct TerrainPairParams {
    const u8* scale_src = nullptr;
    bool init_z_from_actor = false;
};

template <typename T> inline T read_at(const u8* base, usize offset) noexcept {
    T value{};
    std::memcpy(static_cast<void*>(&value), static_cast<const void*>(base + offset), sizeof(T));
    return value;
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    std::memcpy(static_cast<void*>(base + offset), static_cast<const void*>(&value), sizeof(T));
}

constexpr i32 coord_int(i32 fixed) noexcept {
    return fixed >> 16;
}

constexpr i32 fixed_mul_q12(i32 a, i32 b) noexcept {
    return (a * b) >> 12;
}

inline void write_rgb(u8* prim, usize offset, u8 r, u8 g, u8 b) noexcept {
    prim[offset] = r;
    prim[offset + 1u] = g;
    prim[offset + 2u] = b;
}

inline void write_xy(u8* prim, usize offset, i16 x, i16 y) noexcept {
    write_at<i16>(prim, offset, x);
    write_at<i16>(prim, offset + 2u, y);
}

inline void draw_spawn_slot(const PrimOps& ops, const u8* slot, u32 frame_count) noexcept {
    const u16 tpage = ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kFontTpageX, kFontTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 1, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizeDrMode));

    u16 size[2]{read_at<u16>(slot, kSpawnSlotRadiusOffset), 0u};
    u16 scale[2]{};
    Vec2i16 screen{};
    auto* pos_ptr = const_cast<u8*>(slot + kSpawnSlotPosOffset);
    ops.project_world_point(pos_ptr, size, scale);
    ops.camera_project_point(reinterpret_cast<i32*>(pos_ptr), &screen);

    const i16 radius = static_cast<i16>(static_cast<i32>(scale[0]) + static_cast<i32>(frame_count & 1u));
    const u8 core = slot[kSpawnSlotCoreShadeOffset];
    const u8 rim = slot[kSpawnSlotRimShadeOffset];
    u16 angle = 0u;
    do {
        u8* const prim = *ops.cursor;
        ops.set_poly_g3(prim);
        ops.set_semi_trans(prim, 1);
        const i16 x1 = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(angle)));
        const i16 y1 = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(angle)));
        angle = static_cast<u16>(angle + kFanAngleStep);
        const i16 x2 = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(angle)));
        const i16 y2 = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(angle)));
        write_xy(prim, kPolyG3X0Offset, screen.x, screen.y);
        write_xy(prim, kPolyG3X1Offset, x1, y1);
        write_xy(prim, kPolyG3X2Offset, x2, y2);
        write_rgb(prim, kPrimRgb0Offset, core, core, 0u);
        write_rgb(prim, kPolyG3R1Offset, rim, rim, 0u);
        write_rgb(prim, kPolyG3R2Offset, rim, rim, 0u);
        ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizePolyG3));
    } while (angle < kFullTurn);
}

inline void draw_color_fan(const PrimOps& ops, i32* pos, i16 origin, i32 flags, u32 frame_count) noexcept {
    const u16 tpage = ops.get_tpage(kTpageDepth4Bit, kTpageAbrAdd, kColorFanTpageX, kColorFanTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 1, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizeDrMode));

    u8 matrix[32]{};
    ops.camera_set_matrix(matrix);
    Vec2i16 screen{};
    ops.camera_project_point(pos, &screen);
    u16 size[2]{static_cast<u16>(origin), static_cast<u16>(origin)};
    u16 scale[2]{};
    ops.project_world_point(pos, size, scale);
    const i16 radius =
        static_cast<i16>(static_cast<i32>(static_cast<i16>(scale[0])) + static_cast<i32>(frame_count & 1u));
    Vec2i16 point{static_cast<i16>(screen.x + radius), screen.y};

    const u8 r0 = static_cast<u8>((flags & 4) << 5);
    const u8 g0 = static_cast<u8>((flags & 2) << 6);
    const u8 b0 = static_cast<u8>((flags & 1) << 7);
    i32 angle = 0;
    for (i32 i = 0; i < kFanSegments; ++i) {
        u8* const prim = *ops.cursor;
        ops.set_poly_g3(prim);
        ops.set_semi_trans(prim, 1);
        write_xy(prim, kPolyG3X0Offset, screen.x, screen.y);
        write_xy(prim, kPolyG3X1Offset, point.x, point.y);
        angle += static_cast<i32>(kFanAngleStep);
        const u16 wrapped = static_cast<u16>(angle);
        point.x = static_cast<i16>(screen.x + fixed_mul_q12(radius, ops.rcos_fn(wrapped)));
        point.y = static_cast<i16>(screen.y + fixed_mul_q12(radius, ops.rsin_fn(wrapped)));
        write_xy(prim, kPolyG3X2Offset, point.x, point.y);
        write_rgb(prim, kPrimRgb0Offset, r0, g0, b0);
        write_rgb(prim, kPolyG3R1Offset, 0u, 0u, 0u);
        write_rgb(prim, kPolyG3R2Offset, 0u, 0u, 0u);
        ops.gfx_add_prim(kGfxLayerEffectFront, static_cast<i32>(kPrimSizePolyG3));
    }
}

inline void hop_start(u8* actor, u8* current_member, const u8* route_speed_scale) noexcept {
    actor[kActorTimerOffset] = 0u;
    actor[kActorParamOffset] = kHopParamValue;
    const i32 scale = route_speed_scale[3];
    const i32 count = 16 / scale;
    actor[kActorCounterOffset] = static_cast<u8>(count);
    const i32 denom = static_cast<i32>(actor[kActorCounterOffset]) * 4;
    write_at<i32>(actor, kActorVelXOffset, kHopVelXNumerator / denom);
    write_at<i32>(actor, kActorVelYOffset, kHopVelYNumerator / denom);
    write_at<i32>(actor, kActorVelZOffset, kHopVelZ);
    actor[kActorCounterOffset] = kHopFinalCounter;
    actor[kActorVarsOffset + 1u] = kHopStepFlag;
    const i8 slide = read_at<i8>(current_member, kPartyFieldSlideCounterOffset);
    write_at<i8>(current_member, kPartyFieldSlideCounterOffset, static_cast<i8>(slide - 2));
}

inline bool is_party_outside_cell(const u8* actor, i32 party_x, i32 party_y) noexcept {
    const i32 ax = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 ay = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const bool along_x = actor[kActorDirectionOffset] != 0u;
    const i32 primary_party = along_x ? party_y : party_x;
    const i32 primary_actor = along_x ? ay : ax;
    const i32 secondary_party = along_x ? party_x : party_y;
    const i32 secondary_actor = along_x ? ax : ay;
    const i32 center = ((primary_actor + 1) << 16) | kCoordHalf;
    if (std::abs(primary_party - center) > kCoordTwoUnits) {
        return true;
    }
    const i32 edge0 = secondary_actor * kCoordUnit;
    const i32 edge1 = (secondary_actor + 1) * kCoordUnit;
    return std::abs(secondary_party - edge0) > kCoordTwoUnits && std::abs(secondary_party - edge1) > kCoordTwoUnits;
}

inline void advance_outside_party_cell(u8* actor, i32 party_x, i32 party_y) noexcept {
    if (is_party_outside_cell(actor, party_x, party_y)) {
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
}

inline bool is_party_near_cell(const u8* actor, i32 party_x, i32 party_y) noexcept {
    const i32 ax = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 ay = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const bool along_x = actor[kActorDirectionOffset] != kFacingUpLeft;
    const i32 primary_party = along_x ? party_y : party_x;
    const i32 primary_actor = along_x ? ay : ax;
    const i32 secondary_party = along_x ? party_x : party_y;
    const i32 secondary_actor = along_x ? ax : ay;
    const i32 center = ((primary_actor + 1) << 16) | kCoordHalf;
    if (std::abs(primary_party - center) > kCoordHalf) {
        return false;
    }
    return std::abs(secondary_party - (secondary_actor * kCoordUnit)) <= kCoordUnit ||
           std::abs(secondary_party - ((secondary_actor + 1) * kCoordUnit)) <= kCoordUnit;
}

inline void advance_when_party_near(u8* actor, i32 party_x, i32 party_y, u8 game_request, void (*play_se)(u32),
                                    void (*update_fn)()) noexcept {
    if (is_party_near_cell(actor, party_x, party_y)) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeDoorOpen);
        }
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
    update_fn();
}

inline void slide_screen_y(u8* actor, u16 step, i16 threshold, void (*update_fn)()) noexcept {
    const u16 origin = static_cast<u16>(read_at<u16>(actor, kActorScreenYOffset) + step);
    write_at<u16>(actor, kActorScreenYOffset, origin);
    if (static_cast<i16>(origin) >= threshold) {
        actor[kActorStepOffset] = static_cast<u8>(actor[kActorStepOffset] + 1u);
    }
    update_fn();
}

inline void slide_screen_down_16(u8* actor, u8 game_request, void (*play_se)(u32), void (*update_fn)()) noexcept {
    const i16 next = static_cast<i16>(read_at<u16>(actor, kActorScreenYOffset) - kArea168ScreenStep);
    write_at<i16>(actor, kActorScreenYOffset, next);
    if (next <= 0) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeSlideDone);
        }
        actor[kActorStepOffset] = 1u;
    }
    update_fn();
}

inline void advance_countdown(u8* actor, u8 game_request, void (*play_se)(u32), void (*update_fn)(i32)) noexcept {
    const u16 next = static_cast<u16>(read_at<u16>(actor, kActorScreenYOffset) - kArea168ScreenStep);
    write_at<u16>(actor, kActorScreenYOffset, next);
    if (static_cast<i16>(next) <= 0) {
        if (game_request == kGameRequestIdle) {
            play_se(kAreaSeSlideDone);
        }
        actor[kActorStepOffset] = 1u;
    }
    const i16 sort_key = read_at<i16>(actor, kActorSortKeyOffset);
    update_fn(sort_key != 0 ? 0 : -1);
}

inline void draw_hud_banner(i16 x, i16 y, u8 area_draw_flags, void (*draw_sprite)(i16, i16, i32),
                            const u8* (*get_msg_table)(), void (*draw_text)(i32, i32, i32, i32, const u8*)) noexcept {
    if ((area_draw_flags & kAreaDrawBannerMask) == 0u) {
        return;
    }
    draw_sprite(x, y, kBannerLeftSprite);
    draw_sprite(static_cast<i16>(x + kBannerRightOffset), y, kBannerRightSprite);
    const u8* const base = get_msg_table();
    const u8* const offset_base = get_msg_table();
    const u16 first_offset = read_at<u16>(offset_base, 0u);
    draw_text(static_cast<i16>(x + kBannerTextOffset), static_cast<i16>(y + kBannerTextOffset), 0, kBannerTextMaxLength,
              base + first_offset);
}

constexpr u16 make_tpage(u16 tp, u16 abr, u16 x, u16 y) noexcept {
    return static_cast<u16>(((tp & 3u) << 7) | ((abr & 3u) << 5) | ((y & 0x100u) >> 4) | ((x & 0x3FFu) >> 6) |
                            ((y & 0x200u) << 2));
}

inline void set_quad_axis(SVector* v, bool use_y, i16 value) noexcept {
    for (i32 k = 0; k < 4; ++k) {
        if (use_y) {
            v[k].y = value;
        } else {
            v[k].x = value;
        }
    }
}

inline void set_quad_pair_xy(SVector* v, bool use_y, i16 pair02, i16 pair13) noexcept {
    if (use_y) {
        v[0].y = pair02;
        v[2].y = pair02;
        v[1].y = pair13;
        v[3].y = pair13;
    } else {
        v[0].x = pair02;
        v[2].x = pair02;
        v[1].x = pair13;
        v[3].x = pair13;
    }
}

inline void project_and_apply_quad(const PrimOps& ops, SVector* v, u8* prim, u32 tile_word) noexcept {
    i32 depth = 0;
    i32 flag = 0;
    ops.rot_trans_pers4(&v[0], &v[1], &v[2], &v[3], reinterpret_cast<i32*>(prim + kPolyFt4X0Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X1Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X2Offset),
                        reinterpret_cast<i32*>(prim + kPolyFt4X3Offset), &depth, &flag);
    ops.apply_tile_to_quad(tile_word, prim, 1);
}

inline void draw_floor_quad(const PrimOps& ops, const u8* actor, SVector* scratch, u32 sprite_word) noexcept {
    const u16 tpage = make_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
    ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizeDrMode));

    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_shade_tex(prim, 0);

    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 px = coord_int(read_at<i32>(actor, kActorPosXOffset));
    const i32 py = coord_int(read_at<i32>(actor, kActorPosYOffset));
    const u16 sy = read_at<u16>(actor, kActorScreenYOffset);
    if (dir_nonzero) {
        set_quad_axis(scratch, true, static_cast<i16>(((py - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
        const i16 vx0 = static_cast<i16>(((px - 0x7F) << 7) - (static_cast<i32>(sy) - kFloorQuadHalfBias));
        const i16 vx1 =
            static_cast<i16>(((px - kFloorQuadCoordOrigin) << 7) - (static_cast<i32>(sy) + kFloorQuadHalfBias));
        set_quad_pair_xy(scratch, false, vx0, vx1);
    } else {
        set_quad_axis(scratch, false, static_cast<i16>(((px - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
        const i16 vy0 = static_cast<i16>(((py - 0x7F) << 7) + (static_cast<i32>(sy) + kFloorQuadHalfBias));
        const i16 vy1 =
            static_cast<i16>(((py - kFloorQuadCoordOrigin) << 7) + static_cast<i16>(sy - kFloorQuadHalfBias));
        set_quad_pair_xy(scratch, true, vy0, vy1);
    }

    const i32 x0 = (static_cast<i32>(scratch[0].x) + 0x4000) << 9;
    const i32 y0 = (static_cast<i32>(scratch[0].y) + 0x4000) << 9;
    scratch[0].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 + kFloorQuadHalfBias);
    scratch[2].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 + 0x180);
    const i32 x1 = (static_cast<i32>(scratch[1].x) + 0x4000) << 9;
    const i32 y1 = (static_cast<i32>(scratch[1].y) + 0x4000) << 9;
    scratch[1].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 + kFloorQuadHalfBias);
    scratch[3].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 + 0x180);

    project_and_apply_quad(ops, scratch, prim, sprite_word);
    ops.gfx_add_prim(kGfxLayerFieldScene, static_cast<i32>(kPrimSizePolyFt4));
}

inline void fill_pair_row_corners(const u8* actor, SVector* scratch, const u8* scale, i32 i) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i16 sy = read_at<i16>(actor, kActorScreenYOffset);
    const i8 bias = static_cast<i8>(scale[i]);
    const i16 product = static_cast<i16>(sy * bias);
    const i16 off0 = static_cast<i16>(product + kFloorQuadHalfBias);
    const i16 off1 = static_cast<i16>(product - kFloorQuadHalfBias);
    if (dir_nonzero) {
        const i32 px = coord_int(read_at<i32>(actor, kActorPosXOffset));
        const i32 base = (px + (i - kFloorQuadCoordOrigin)) << 7;
        set_quad_pair_xy(scratch, false, static_cast<i16>(base - off0), static_cast<i16>(base - off1));
    } else {
        const i32 py = coord_int(read_at<i32>(actor, kActorPosYOffset));
        const i16 base = static_cast<i16>((py - (i + 0x7F)) << 7);
        set_quad_pair_xy(scratch, true, static_cast<i16>(base + off0), static_cast<i16>(base + off1));
    }
}

inline void update_terrain_pair(const PrimOps& ops, const u8* actor, SVector* scratch,
                                const TerrainPairParams& params) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const u16 pos_z = static_cast<u16>(coord_int(read_at<i32>(actor, kActorPosZOffset)));
    if (dir_nonzero) {
        set_quad_axis(scratch, true,
                      static_cast<i16>(((coord_int(pos_y) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    } else {
        set_quad_axis(scratch, false,
                      static_cast<i16>(((coord_int(pos_x) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    }
    if (params.init_z_from_actor) {
        scratch[0].z = static_cast<i16>(pos_z - kArea168InitZOffset);
        scratch[1].z = scratch[0].z;
        scratch[2].z = static_cast<i16>(pos_z);
        scratch[3].z = scratch[2].z;
    }

    const u16 tpage = make_tpage(kTpageDepth8Bit, kTpageAbrHalf, kFloorQuadTpageX, kFloorQuadTpageY);
    const i32 gravity = read_at<i32>(actor, kActorGravityOffset);
    for (i32 i = 0; i < 2; ++i) {
        ops.set_draw_mode(*ops.cursor, 0, 0, tpage, nullptr);
        ops.cell_add_prim(pos_x, pos_y, -1, static_cast<i32>(kPrimSizeDrMode));
        u8* const prim = *ops.cursor;
        ops.set_poly_ft4(prim);
        ops.set_shade_tex(prim, 0);
        fill_pair_row_corners(actor, scratch, params.scale_src, i);

        const i32 x0 = (static_cast<i32>(scratch[0].x) + 0x4000) << 9;
        const i32 y0 = (static_cast<i32>(scratch[0].y) + 0x4000) << 9;
        scratch[0].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 - pos_z - kArea168InitZOffset);
        scratch[2].z = static_cast<i16>(-ops.height_sample(x0, y0) / 2 - pos_z);
        const i32 x1 = (static_cast<i32>(scratch[1].x) + 0x4000) << 9;
        const i32 y1 = (static_cast<i32>(scratch[1].y) + 0x4000) << 9;
        scratch[1].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 - pos_z - kArea168InitZOffset);
        scratch[3].z = static_cast<i16>(-ops.height_sample(x1, y1) / 2 - pos_z);

        const u32 tile = (static_cast<u32>(actor[kActorDirectionOffset]) << 21) | static_cast<u32>(gravity + i);
        project_and_apply_quad(ops, scratch, prim, tile);
        ops.cell_add_prim(pos_x, pos_y, -1, static_cast<i32>(kPrimSizePolyFt4));
    }
}

inline void update_floor_pair(const PrimOps& ops, const u8* actor, SVector* scratch,
                              const FloorPairParams& params) noexcept {
    const bool dir_nonzero = actor[kActorDirectionOffset] != 0u;
    const i32 pos_x = read_at<i32>(actor, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(actor, kActorPosYOffset);
    const u16 pos_z = static_cast<u16>(coord_int(read_at<i32>(actor, kActorPosZOffset)));
    if (dir_nonzero) {
        set_quad_axis(scratch, true,
                      static_cast<i16>(((coord_int(pos_y) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    } else {
        set_quad_axis(scratch, false,
                      static_cast<i16>(((coord_int(pos_x) - kFloorQuadCoordOrigin) << 7) | kFloorQuadHalfBias));
    }
    scratch[0].z = static_cast<i16>(pos_z - params.top_z);
    scratch[1].z = scratch[0].z;
    scratch[2].z = static_cast<i16>(pos_z);
    scratch[3].z = scratch[2].z;

    const i16 sx = read_at<i16>(actor, kActorScreenXOffset);
    const u32 dir_bits = static_cast<u32>(actor[kActorDirectionOffset]) << 21;
    for (i32 i = 0; i < 2; ++i) {
        u8* const prim = *ops.cursor;
        ops.set_poly_ft4(prim);
        ops.set_shade_tex(prim, 0);
        fill_pair_row_corners(actor, scratch, params.scale_src, i);
        const u32 tile = dir_bits | params.base_tile_word | static_cast<u32>(sx + i);
        project_and_apply_quad(ops, scratch, prim, tile);
        ops.cell_add_prim(pos_x, pos_y, static_cast<i8>(params.layer_arg), static_cast<i32>(kPrimSizePolyFt4));
    }

    const u16 sort_key = read_at<u16>(actor, kActorSortKeyOffset);
    if (sort_key == 0u) {
        return;
    }
    u8* const prim = *ops.cursor;
    ops.set_poly_ft4(prim);
    ops.set_shade_tex(prim, 0);
    if (dir_nonzero) {
        const i16 px = static_cast<i16>(coord_int(pos_x));
        const i16 a = static_cast<i16>((px << 7) - 0x40C0);
        const i16 b = static_cast<i16>(((px - 0x81) << 7) | kFloorQuadHalfBias);
        set_quad_pair_xy(scratch, false, a, b);
    } else {
        const i16 py = static_cast<i16>(coord_int(pos_y));
        const i16 a = static_cast<i16>(((py - 0x81) << 7) | kFloorQuadHalfBias);
        const i16 b = static_cast<i16>((py << 7) - 0x40C0);
        set_quad_pair_xy(scratch, true, a, b);
    }
    if (params.use_extra_z) {
        scratch[0].z = static_cast<i16>(pos_z - params.extra_z);
        scratch[1].z = scratch[0].z;
    }
    project_and_apply_quad(ops, scratch, prim,
                           read_at<u32>(params.extra_quads_bytes, static_cast<usize>(sort_key) * 4u));
    ops.cell_add_prim(pos_x, pos_y, 0, static_cast<i32>(kPrimSizePolyFt4));
}

} // namespace bof3::area_overlay_ops
