#pragma once

#include <bof3/domain/area/scene_extra_layout.hpp>

namespace bof3::area_scene_extra_ops {

struct EncounterCameraOps {
    const u8* enemies = nullptr;
    const u8* placement = nullptr;
    const SVector* camera_angle = nullptr;
    const Vec2i16* encounter_offsets = nullptr;
    const i16* motion_offsets = nullptr;
    i32* average_height = nullptr;
    i32 (*height_sample)(i32 x, i32 y) = nullptr;
    u8 (*count_order)(i32 mode) = nullptr;
    void (*rot_matrix)(const SVector* angle, Matrix3x3* out) = nullptr;
    void (*apply_matrix)(const Matrix3x3* m, const SVector* v, Vector3i32* out) = nullptr;
    void (*set_rot_matrix)(const Matrix3x3* m) = nullptr;
    void (*set_trans_matrix)(const Matrix3x3* m) = nullptr;
};

inline void camera_set_encounter(const EncounterCameraOps& ops, i32 mode) noexcept {
    i32 count = 0;
    i32 total_height = 0;
    for (i32 i = 0; i < kEncounterSlotCount; ++i) {
        const u8* const entry = ops.enemies + static_cast<usize>(i) * kEncounterEnemyStride;
        if (entry[kEncounterEnemyActiveOffset] != 0u) {
            count += 1;
            total_height += static_cast<i16>(ops.height_sample(read_at<i32>(entry, kEncounterEnemyPosXOffset),
                                                               read_at<i32>(entry, kEncounterEnemyPosYOffset)));
        }
    }
    i32 index = 0;
    while (static_cast<u8>(index) < ops.count_order(1)) {
        count += 1;
        const usize party_off = kEncounterPlacementPartyOffset +
                                static_cast<usize>(static_cast<u8>(index)) * kEncounterPlacementPartyStride;
        total_height += static_cast<i16>(
            ops.height_sample(read_at<i32>(ops.placement, party_off), read_at<i32>(ops.placement, party_off + 4u)));
        index += 1;
    }

    const i32 avg = ((total_height / count) >> 5) << 5;
    *ops.average_height = avg;

    Matrix3x3 matrix{};
    ops.rot_matrix(ops.camera_angle, &matrix);
    const auto mode_idx = static_cast<usize>(mode & 0xFF);
    const i32 off_x = ops.encounter_offsets[mode_idx].x;
    const i32 off_y = ops.encounter_offsets[mode_idx].y;
    const SVector vec_in{
        .x = static_cast<i16>(kAreaCoordOrigin - ((read_at<i32>(ops.placement, 0u) + (off_x << 16)) >> 9)),
        .y = static_cast<i16>(kAreaCoordOrigin - ((read_at<i32>(ops.placement, 4u) + (off_y << 16)) >> 9)),
        .z = static_cast<i16>(avg >> 1),
        .pad = 0,
    };
    Vector3i32 vec_out{};
    ops.apply_matrix(&matrix, &vec_in, &vec_out);
    matrix.t[0] = vec_out.x + ops.motion_offsets[0];
    matrix.t[1] = vec_out.y + ops.motion_offsets[1];
    matrix.t[2] = vec_out.z + ops.motion_offsets[2] + kEncounterCamOffsetZ;
    ops.rot_matrix(ops.camera_angle, &matrix);
    ops.set_rot_matrix(&matrix);
    ops.set_trans_matrix(&matrix);
}

} // namespace bof3::area_scene_extra_ops
