#pragma once

#include <bof3/domain/memory_io.hpp>

namespace bof3::domain::bmagic {

inline constexpr usize kPolyG3X0Offset = 0x0Cu;
inline constexpr usize kPolyG3X1Offset = 0x14u;
inline constexpr usize kPolyG3X2Offset = 0x1Cu;
inline constexpr usize kSpikeVariantOffset = 0x04u;
inline constexpr usize kSpikeArgCountOffset = 0x09u;
inline constexpr usize kSpikePosXOffset = 0x34u;
inline constexpr usize kSpikePosYOffset = 0x38u;

inline constexpr i16 kSpikeRadius = 0x30;
inline constexpr i16 kSpikeTipZ = 0x50;
inline constexpr u16 kSpikeTpageX = 320u;
inline constexpr u16 kSpikeTpageY = 256u;
inline constexpr usize kSpikeQuadCount = 4u;
inline constexpr usize kSpikeColorVariantStride = 12u;
inline constexpr usize kSpikeColorTriStride = 3u;
inline constexpr usize kScratchVectorsOffset = 0x10u;
inline constexpr usize kScratchVectorStride = 8u;
inline constexpr usize kSpikeScratchRadiusOffset = 0u;
inline constexpr usize kSpikeScratchTipZOffset = 2u;
inline constexpr usize kSpikeScratchAngleOffset = 4u;
inline constexpr usize kSpikeScratchROffset = 8u;
inline constexpr usize kSpikeScratchGOffset = 10u;
inline constexpr usize kSpikeScratchBOffset = 12u;
inline constexpr usize kSpikeScratchIndexOffset = 14u;
inline constexpr usize kSpikeVecYOffset = 2u;
inline constexpr usize kSpikeVecZOffset = 4u;
inline constexpr usize kSpikeAngleStep = 8u;
inline constexpr i32 kSpikeAngleMask = 0x1F;
inline constexpr i32 kSpikeAngleShift = 7;
inline constexpr i32 kSpikeCellLayerOffset = 2;

struct BuffSpikeDrawOps {
    u8* (*get_self)() = nullptr;
    u8** cursor = nullptr;
    u8* (*get_scratch)() = nullptr;
    const u8* outer_colors = nullptr;
    const u8* inner_colors = nullptr;
    void (*set_draw_mode)(void* prim, i32 dfe, i32 dtd, i32 tpage, void* tw) = nullptr;
    void (*set_poly_g3)(void* prim) = nullptr;
    void (*set_semi_trans)(void* prim, i32 abe) = nullptr;
    void (*cell_add_prim)(i32 x, i32 y, i32 offset, i32 size) = nullptr;
    void (*cell_add_prims)(i32 x, i32 y, const i32* values, void* base, i32 count, i32 stride, i32 offset) = nullptr;
    i32 (*rot_average_3)(void* v0, void* v1, void* v2, i32* x0, i32* x1, i32* x2, i32* depth, i32* flag) = nullptr;
    u16 (*get_tpage)(i32 tp, i32 abr, i32 x, i32 y) = nullptr;
    i32 (*rcos_fn)(i32 angle) = nullptr;
    i32 (*rsin_fn)(i32 angle) = nullptr;
};

inline void emit_spike_pass(const BuffSpikeDrawOps& ops, const u8* palette, i16 tip_z, i32 base_count,
                            bool init_radii) noexcept {
    u8* const base = *ops.cursor;
    i32 values[kSpikeQuadCount]{};
    i32 depth = 0;
    i32 flag = 0;
    u8* const scratch = ops.get_scratch();

    for (usize q = 0u; q < kSpikeQuadCount; ++q) {
        const i32 idx = base_count + static_cast<i32>(q * kSpikeAngleStep);
        if (init_radii) {
            write_at<i16>(scratch, kSpikeScratchTipZOffset, kSpikeTipZ);
            write_at<i16>(scratch, kSpikeScratchRadiusOffset, kSpikeRadius);
        }
        write_at<i16>(scratch, kSpikeScratchIndexOffset, static_cast<i16>(q));

        const usize color_off = static_cast<usize>(ops.get_self()[kSpikeVariantOffset]) * kSpikeColorVariantStride +
                                q * kSpikeColorTriStride;
        const u8 r = palette[color_off];
        const u8 g = palette[color_off + 1u];
        const u8 b = palette[color_off + kBlueOffsetBytes];
        write_at<i16>(scratch, kSpikeScratchROffset, r);
        write_at<i16>(scratch, kSpikeScratchGOffset, g);
        write_at<i16>(scratch, kSpikeScratchBOffset, b);

        u8* const v0 = scratch + kScratchVectorsOffset;
        u8* const v1 = v0 + kScratchVectorStride;
        u8* const v2 = v1 + kScratchVectorStride;
        const i16 radius = read_at<i16>(scratch, kSpikeScratchRadiusOffset);
        write_at<i16>(v0, 0u, 0);
        write_at<i16>(v0, kSpikeVecYOffset, 0);
        write_at<i16>(v0, kSpikeVecZOffset, tip_z);

        const i16 a0 = static_cast<i16>((idx & kSpikeAngleMask) << kSpikeAngleShift);
        write_at<i16>(scratch, kSpikeScratchAngleOffset, a0);
        write_at<i16>(v1, 0u, static_cast<i16>(fixed_mul_q12(ops.rsin_fn(a0), radius)));
        write_at<i16>(v1, kSpikeVecYOffset, static_cast<i16>(fixed_mul_q12(ops.rcos_fn(a0), radius)));
        write_at<i16>(v1, kSpikeVecZOffset, 0);

        const i16 a1 =
            static_cast<i16>(((idx + static_cast<i32>(kSpikeAngleStep)) & kSpikeAngleMask) << kSpikeAngleShift);
        write_at<i16>(scratch, kSpikeScratchAngleOffset, a1);
        write_at<i16>(v2, 0u, static_cast<i16>(fixed_mul_q12(ops.rsin_fn(a1), radius)));
        write_at<i16>(v2, kSpikeVecYOffset, static_cast<i16>(fixed_mul_q12(ops.rcos_fn(a1), radius)));
        write_at<i16>(v2, kSpikeVecZOffset, 0);

        u8* const prim = *ops.cursor;
        ops.set_poly_g3(prim);
        ops.set_semi_trans(prim, 0);
        values[q] = ops.rot_average_3(v0, v1, v2, reinterpret_cast<i32*>(prim + kPolyG3X0Offset),
                                      reinterpret_cast<i32*>(prim + kPolyG3X1Offset),
                                      reinterpret_cast<i32*>(prim + kPolyG3X2Offset), &depth, &flag);
        write_rgb(prim, kPrimRgb0Offset, r, g, b);
        write_rgb(prim, kPrimRgb1Offset, r, g, b);
        write_rgb(prim, kPrimRgb2Offset, r, g, b);
        *ops.cursor += kPrimSizePolyG3;
    }

    const u8* const self = ops.get_self();
    ops.cell_add_prims(read_at<i32>(self, kSpikePosXOffset), read_at<i32>(self, kSpikePosYOffset), values, base,
                       static_cast<i32>(kSpikeQuadCount), static_cast<i32>(kPrimSizePolyG3), kSpikeCellLayerOffset);
}

inline void draw_buff_spikes(const BuffSpikeDrawOps& ops) noexcept {
    ops.set_draw_mode(*ops.cursor, 0, 1, ops.get_tpage(0, 1, kSpikeTpageX, kSpikeTpageY), nullptr);
    const u8* const self = ops.get_self();
    ops.cell_add_prim(read_at<i32>(self, kSpikePosXOffset), read_at<i32>(self, kSpikePosYOffset), kSpikeCellLayerOffset,
                      static_cast<i32>(kPrimSizeDrMode));
    const i32 base_count = ops.get_self()[kSpikeArgCountOffset];
    emit_spike_pass(ops, ops.outer_colors, kSpikeTipZ, base_count, true);
    emit_spike_pass(ops, ops.inner_colors, static_cast<i16>(-kSpikeTipZ), base_count, false);
}

} // namespace bof3::domain::bmagic
