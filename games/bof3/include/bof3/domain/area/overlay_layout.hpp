#pragma once

#include <bof3/domain/state/record_io.hpp>
#include <bof3/types.hpp>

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

template <typename T> [[nodiscard]] inline T read_at(const u8* base, usize offset) noexcept {
    return bof3::domain::state::read_at<T>(base, offset);
}

template <typename T> inline void write_at(u8* base, usize offset, T value) noexcept {
    bof3::domain::state::write_at<T>(base, offset, value);
}

[[nodiscard]] constexpr i32 coord_int(i32 fixed) noexcept {
    return fixed >> 16;
}

[[nodiscard]] constexpr i32 fixed_mul_q12(i32 a, i32 b) noexcept {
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

[[nodiscard]] constexpr u16 make_tpage(u16 tp, u16 abr, u16 x, u16 y) noexcept {
    return static_cast<u16>(((tp & 3u) << 7) | ((abr & 3u) << 5) | ((y & 0x100u) >> 4) | ((x & 0x3FFu) >> 6) |
                            ((y & 0x200u) << 2));
}

} // namespace bof3::area_overlay_ops
