#pragma once

#include <bof3/types.hpp>

#include <array>
#include <cstring>

namespace bof3::area_scene_extra_ops {

// Verified LP64 struct sizes and field offsets.
inline constexpr usize kActorStride = 0xA8u;
inline constexpr usize kActorFlagsOffset = 0x00u;
inline constexpr usize kActorModeOffset = 0x01u;
inline constexpr usize kActorStepOffset = 0x02u;
inline constexpr usize kActorVarsOffset = 0x03u;
inline constexpr usize kActorOptionFlagsOffset = 0x07u;
inline constexpr usize kActorDirectionOffset = 0x08u;
inline constexpr usize kActorTimerOffset = 0x09u;
inline constexpr usize kActorActiveFlagsOffset = 0x24u;
inline constexpr usize kActorDrawLayerOffset = 0x29u;
inline constexpr usize kActorScreenXOffset = 0x2Eu;
inline constexpr usize kActorScreenYOffset = 0x30u;
inline constexpr usize kActorSortKeyOffset = 0x32u;
inline constexpr usize kActorPosXOffset = 0x34u;
inline constexpr usize kActorPosYOffset = 0x38u;
inline constexpr usize kActorPosZOffset = 0x3Cu;
inline constexpr usize kActorRange54Offset = 0x60u;
inline constexpr usize kActorTintRgbFlagsOffset = 0x6Cu;
inline constexpr usize kActorScreenDepthOffset = 0x70u;

inline constexpr usize kPartyMemberStride = 0x150u;
inline constexpr usize kPartyMemberScriptSectionOffset = 0x2Cu;
inline constexpr usize kPartyMemberCharIdOffset = 0x89u;
inline constexpr usize kPartyMemberFieldOffset = 0x128u;
inline constexpr usize kPartyMemberFieldIndexOffset = 0x134u;
inline constexpr usize kPartyMemberFieldStepOffset = 0x13Au;
inline constexpr usize kPartyMemberFieldModeOffset = 0x13Bu;
inline constexpr usize kPartyMemberCharIndexOffset = 0x14Cu;

inline constexpr usize kGameCurrentOffset = 0x3F0u;
inline constexpr usize kGamePartySizeOffset = 0x3F8u;
inline constexpr usize kGameFlagsOffset = 0x3FCu;
inline constexpr usize kGameWalkFlagsOffset = 0x3FEu;
inline constexpr usize kSaveCharactersOffset = 0x90u;
inline constexpr usize kSaveCharStride = 0xA4u;
inline constexpr usize kSaveCharStatusOffset = 0x0Cu;
inline constexpr usize kSavePartyFieldOrderOffset = 0x682u;

inline constexpr usize kAreaLoadScripts14Offset = 0x28u;
inline constexpr usize kAreaLoadActorIndicesOffset = 0x30u;
inline constexpr usize kEncounterEnemyStride = 0x0Cu;
inline constexpr usize kEncounterEnemyActiveOffset = 0x00u;
inline constexpr usize kEncounterEnemyPosXOffset = 0x04u;
inline constexpr usize kEncounterEnemyPosYOffset = 0x08u;
inline constexpr usize kEncounterPlacementPartyOffset = 0x08u;
inline constexpr usize kEncounterPlacementPartyStride = 0x08u;
inline constexpr usize kAreaMapOriginXOffset = 0x08u;
inline constexpr usize kAreaMapOriginYOffset = 0x0Au;

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kActorFlagHidden = 0x40u;
inline constexpr u8 kActorFlagCulled = 0x80u;
inline constexpr u8 kActorActiveDrawFront = 0x10u;
inline constexpr u8 kStatusConfused = 0x20u;
inline constexpr u8 kGameRequestIdle = 0u;
inline constexpr u8 kGameRequestBattle = 3u;
inline constexpr u8 kGfxLayerBattleScene = 4u;
inline constexpr u16 kGameFlagScrollLock = 1u << 3;
inline constexpr u16 kGameFlagScriptActive = 1u << 8;
inline constexpr u16 kAreaWalkBusyAll = 0x07u;
inline constexpr u16 kAreaWalkMapLoading = 1u << 15;
inline constexpr u8 kEntityMax = 30u;
inline constexpr u8 kGridActorCapacity = 40u;
inline constexpr i32 kEncounterSlotCount = 8;
inline constexpr i32 kEncounterCamOffsetZ = 0x1194;
inline constexpr i32 kAreaCoordOrigin = 0x4000;
inline constexpr i32 kScreenWidth = 320;
inline constexpr i32 kScreenHeight = 240;
inline constexpr i32 kHalfMask = 0xFFFF;
inline constexpr u8 kFollowerIdleThreshold = 0xF1u;
inline constexpr u8 kFollowerIdleMode = 8u;
inline constexpr u8 kFollowerActionMode = 9u;
inline constexpr u8 kSceneWildcardId = 0x80u;
inline constexpr u8 kSceneTakenSentinel = 0xFFu;

struct SVector {
    i16 x = 0;
    i16 y = 0;
    i16 z = 0;
    i16 pad = 0;
};

struct Vector3i32 {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
    i32 pad = 0;
};

struct Matrix3x3 {
    i16 m[3][3]{};
    i16 pad = 0;
    i32 t[3]{};
};

struct Vec2i16 {
    i16 x = 0;
    i16 y = 0;
};

struct GameReset {
    u8 flags = 0u;
    u8 countdown = 0u;
    u8 count = 0u;
    u8 script_index = 0u;
    u8 move_mode = 0u;
    u8 direction = 0u;
    u8 pad6 = 0u;
    u8 wait = 0u;
    u8 pad8 = 0u;
    u8 pad9 = 0u;
    u8 cursor = 0u;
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

inline bool try_follower_idle_action(u8* game, const u8* save_data, u8 game_request, u8* (*get_self)(),
                                     i32 (*rand_fn)(), void (*script_request)(i32)) noexcept {
    if (game[kPartyMemberFieldModeOffset] == kFollowerIdleMode || game_request != kGameRequestIdle) {
        return false;
    }
    u8* const current = read_at<u8*>(game, kGameCurrentOffset);
    const u8 char_idx = current[kPartyMemberCharIndexOffset];
    if ((save_data[kSaveCharactersOffset + static_cast<usize>(char_idx) * kSaveCharStride + kSaveCharStatusOffset] &
         kStatusConfused) != 0u) {
        return false;
    }
    current[kPartyMemberFieldStepOffset] = static_cast<u8>(current[kPartyMemberFieldStepOffset] + 1u);
    if (current[kPartyMemberFieldStepOffset] < kFollowerIdleThreshold) {
        return false;
    }
    current[kPartyMemberFieldStepOffset] = 0u;
    if (game[kPartyMemberFieldModeOffset] == kFollowerActionMode) {
        return false;
    }
    const u8 slot = get_self()[kActorVarsOffset + 2u];
    const auto other_idx = static_cast<usize>(slot ^ 3u);
    if (game[other_idx * kPartyMemberStride + kPartyMemberFieldModeOffset] == kFollowerActionMode) {
        return false;
    }
    if (static_cast<i32>(slot) != ((rand_fn() & 1) + 1)) {
        return false;
    }
    u8* const cur2 = read_at<u8*>(game, kGameCurrentOffset);
    cur2[kPartyMemberFieldModeOffset] = kFollowerActionMode;
    script_request(get_self()[kActorDirectionOffset]);
    get_self()[kActorTimerOffset] = 2u;
    get_self()[kActorModeOffset] = 6u;
    get_self()[kActorStepOffset] = 0u;
    return true;
}

inline void queue_party_draw(u8* game, u8 game_request, void (*set_self)(u8*), void (*set_draw_mode)(),
                             void (*add_grid_actor)()) noexcept {
    const i32 party_size = game[kGamePartySizeOffset];
    for (i32 index = party_size - 1; index >= 0; --index) {
        u8* const member = game + static_cast<usize>(index) * kPartyMemberStride;
        if ((member[kActorFlagsOffset] & kActorFlagHidden) == 0u) {
            set_self(member);
            if (game_request == kGameRequestBattle) {
                set_draw_mode();
            } else {
                add_grid_actor();
            }
        }
    }
}

inline void queue_actors(u8* actors, u8 area_draw_mode, void (*set_self)(u8*), u8* (*get_self)(),
                         void (*project_for_draw)(), void (*add_grid_actor)()) noexcept {
    u8 index = 0u;
    do {
        u8* const entity = actors + static_cast<usize>(index) * kActorStride;
        set_self(entity);
        if ((entity[kActorFlagsOffset] & kActorFlagInUse) == 0u) {
            index = static_cast<u8>(index + 1u);
            continue;
        }
        const u8 kind = entity[kActorVarsOffset + 3u];
        if (kind != 9u) {
            entity[kActorDrawLayerOffset] =
                (entity[kActorActiveFlagsOffset] & kActorActiveDrawFront) != 0u ? 4u : area_draw_mode;
        } else if (area_draw_mode == kGfxLayerBattleScene) {
            index = static_cast<u8>(index + 1u);
            continue;
        }
        if (get_self()[kActorVarsOffset + 3u] == 10u) {
            index = static_cast<u8>(index + 1u);
            project_for_draw();
        } else {
            add_grid_actor();
            index = static_cast<u8>(index + 1u);
        }
    } while (index < kEntityMax);
}

inline void queue_battle_actors(u8* actors, void (*set_self)(u8*), void (*project_for_draw)(),
                                void (*set_draw_mode)()) noexcept {
    u8 index = 0u;
    do {
        u8* const entity = actors + static_cast<usize>(index) * kActorStride;
        set_self(entity);
        const u8 kind = entity[kActorVarsOffset + 3u];
        if ((kind >= 8u || kind == 7u) && (entity[kActorFlagsOffset] & kActorFlagInUse) != 0u) {
            if (kind == 10u) {
                index = static_cast<u8>(index + 1u);
                project_for_draw();
                continue;
            }
            if (kind != 9u) {
                set_draw_mode();
            }
        }
        index = static_cast<u8>(index + 1u);
    } while (index < kEntityMax);
}

inline void normalize_corner_cell(u8& code) noexcept {
    if ((code & 0xF0u) == 0x20u) {
        code = static_cast<u8>(code & 0x21u);
    }
}

inline u8 sample_corner_cell(i16 cx, i16 cy, u8 mask_cells, u8 (*get_code)(i32, i32)) noexcept {
    u8 code = get_code(cx, cy);
    if (mask_cells != 0u) {
        code = static_cast<u8>(code & 0xF0u);
    }
    return code;
}

inline u8 cell_neighborhood_clear(i32 pos_x, i32 pos_y, u8 wanted_code, u8 mask_cells,
                                  u8 (*get_code)(i32, i32)) noexcept {
    const i16 ix = static_cast<i16>(coord_int(pos_x));
    const i16 iy = static_cast<i16>(coord_int(pos_y));
    const bool fx = (pos_x & kHalfMask) != 0;
    const bool fy = (pos_y & kHalfMask) != 0;
    if (fx && fy) {
        const std::array<u8, 4> cells{
            sample_corner_cell(ix, iy, mask_cells, get_code),
            sample_corner_cell(static_cast<i16>(ix - 1), iy, mask_cells, get_code),
            sample_corner_cell(ix, static_cast<i16>(iy - 1), mask_cells, get_code),
            sample_corner_cell(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1), mask_cells, get_code),
        };
        for (const u8 c : cells) {
            if (c == wanted_code) {
                return 0u;
            }
        }
        return 1u;
    }
    if (fx) {
        const u8 c0 = sample_corner_cell(ix, iy, mask_cells, get_code);
        const u8 c1 = sample_corner_cell(static_cast<i16>(ix - 1), iy, mask_cells, get_code);
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    if (fy) {
        const u8 c0 = sample_corner_cell(ix, iy, mask_cells, get_code);
        const u8 c1 = sample_corner_cell(ix, static_cast<i16>(iy - 1), mask_cells, get_code);
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    return sample_corner_cell(ix, iy, mask_cells, get_code) == wanted_code ? 0u : 1u;
}

inline u8 cell_corners_lack_code(i32 pos_x, i32 pos_y, u8 wanted_code, u8 mask_cells,
                                 u8 (*get_code)(i32, i32)) noexcept {
    const i16 ix = static_cast<i16>(coord_int(pos_x));
    const i16 iy = static_cast<i16>(coord_int(pos_y));
    const bool fx = (pos_x & kHalfMask) != 0;
    const bool fy = (pos_y & kHalfMask) != 0;

    if (fx && fy) {
        std::array<u8, 4> cells{
            get_code(static_cast<i16>(ix - 1), static_cast<i16>(iy + 1)),
            get_code(static_cast<i16>(ix + 1), static_cast<i16>(iy - 1)),
            get_code(static_cast<i16>(ix + 1), static_cast<i16>(iy + 1)),
            get_code(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1)),
        };
        for (u8& c : cells) {
            normalize_corner_cell(c);
            if (mask_cells != 0u) {
                c = static_cast<u8>(c & 0xF0u);
            }
            if (c == wanted_code) {
                return 0u;
            }
        }
        return 1u;
    }
    if (fx) {
        u8 c0 = get_code(static_cast<i16>(ix - 1), static_cast<i16>(iy + 1));
        u8 c1 = get_code(static_cast<i16>(ix + 1), static_cast<i16>(iy - 1));
        normalize_corner_cell(c0);
        normalize_corner_cell(c1);
        if (mask_cells != 0u) {
            c0 = static_cast<u8>(c0 & 0xF0u);
            c1 = static_cast<u8>(c1 & 0xF0u);
        }
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    if (fy) {
        u8 c0 = get_code(static_cast<i16>(ix - 1), static_cast<i16>(iy + 1));
        u8 c1 = get_code(static_cast<i16>(ix + 1), static_cast<i16>(iy - 1));
        normalize_corner_cell(c0);
        normalize_corner_cell(c1);
        if (mask_cells != 0u) {
            c0 = static_cast<u8>(c0 & 0xF0u);
            c1 = static_cast<u8>(c1 & 0xF0u);
        }
        return (c0 == wanted_code || c1 == wanted_code) ? 0u : 1u;
    }
    return sample_corner_cell(static_cast<i16>(ix - 1), static_cast<i16>(iy - 1), mask_cells, get_code) == wanted_code
               ? 0u
               : 1u;
}

inline u8 area_cell_test_corners(i32 pos_x, i32 pos_y, i32 flag, i32 wanted_code, u8 mask_cells,
                                 u8 (*get_code)(i32, i32)) noexcept {
    const u8 code = static_cast<u8>(wanted_code);
    if (flag != 0) {
        return cell_corners_lack_code(pos_x, pos_y, code, mask_cells, get_code);
    }
    return cell_neighborhood_clear(pos_x, pos_y, code, mask_cells, get_code);
}

inline void scene_clear_member_state(u8* record) noexcept {
    write_at<u32>(record, 0u, 0u);  // flags, countdown, count, script_index
    write_at<u16>(record, 4u, 3u);  // move_mode = 3, direction = 0
    record[7] = 0u;                 // wait
    write_at<u16>(record, 10u, 0u); // cursor (s16/u16)
}

struct SceneSetupOps {
    u8* game = nullptr;
    u8* save_data = nullptr;
    u8* scratch = nullptr;
    u8** (*get_area_loads)() = nullptr;
    u16 area_id = 0u;
    void (*set_self)(u8*) = nullptr;
    u8* (*get_self)() = nullptr;
    void (*party_swap)(i32 a, i32 b, i32 flag) = nullptr;
    void (*battlers_clear_state)(i32 slot) = nullptr;
    void (*palette_load)(u8* clut, i32 flag) = nullptr;
    u8* palette_stage = nullptr;
    void (*scroll_start_route)(i32 route) = nullptr;
    u32 (*pack_addr)(const void* ptr) = nullptr;
};

inline bool match_scene_party_slots(const SceneSetupOps& ops, const u8* ids, u8 count) noexcept {
    u8* const values = ops.scratch;
    u8* const slots = ops.scratch + 4u;
    u8* const taken = ops.scratch + 8u;
    const u8 size = ops.game[kGamePartySizeOffset];
    if (size != count) {
        return false;
    }
    for (u8 i = 0u; i < size; ++i) {
        taken[i] = ops.save_data[kSavePartyFieldOrderOffset + static_cast<usize>(i)];
    }
    for (u8 i = 0u; i < count; ++i) {
        const u8 wanted = ids[i];
        u8 j = 0u;
        for (; j < size; ++j) {
            const u8* const member = ops.game + static_cast<usize>(j) * kPartyMemberStride;
            const bool match = wanted != kSceneWildcardId ? (member[kPartyMemberCharIdOffset] == wanted)
                                                          : (taken[j] != kSceneTakenSentinel);
            if (match) {
                values[i] = member[kPartyMemberScriptSectionOffset];
                slots[i] = j;
                taken[j] = kSceneTakenSentinel;
                break;
            }
        }
        if (wanted != kSceneWildcardId && j == size) {
            return false;
        }
    }
    for (u8 i = 0u; i < count; ++i) {
        ops.save_data[kSavePartyFieldOrderOffset + static_cast<usize>(i)] =
            ops.game[static_cast<usize>(slots[i]) * kPartyMemberStride + kPartyMemberCharIdOffset];
    }
    for (u8 i = 0u; static_cast<i32>(i) < static_cast<i32>(count) - 1; ++i) {
        if (i != slots[i]) {
            ops.party_swap(i, slots[i], 0);
            for (u8 j = i; j < count; ++j) {
                if (i == slots[j]) {
                    slots[j] = slots[i];
                    break;
                }
            }
        }
    }
    return true;
}

inline void place_scene_party_members(const SceneSetupOps& ops, const u8* ids) noexcept {
    const u8* const area_load = ops.get_area_loads()[ops.area_id];
    const auto* const actor_indices = read_at<const uptr*>(area_load, kAreaLoadActorIndicesOffset);
    const i32 count = ops.game[kGamePartySizeOffset];
    for (i32 i = 0; i < count; ++i) {
        u8* const member = ops.game + static_cast<usize>(i) * kPartyMemberStride;
        ops.set_self(member);
        member[kActorFlagsOffset] = static_cast<u8>(member[kActorFlagsOffset] & 0xDFu);
        u8* self = ops.get_self();
        self[kActorTintRgbFlagsOffset] = 2u;
        self[0x6Du] = 0u;
        self[0x6Eu] = 0u;
        self[0x6Fu] = 0u;
        ops.battlers_clear_state(i);
        self = ops.get_self();
        self[kActorModeOffset] = 2u;
        self[kActorOptionFlagsOffset] = 0u;
        self[kActorTimerOffset] = 0u;
        const uptr actor_entry = actor_indices[ids[i]];
        write_at<u32>(member, kPartyMemberFieldIndexOffset, ops.pack_addr(reinterpret_cast<const void*>(actor_entry)));
        scene_clear_member_state(member + kPartyMemberFieldOffset);
        const u8 palette_slot = ops.get_self()[kActorVarsOffset + 2u];
        ops.palette_load(ops.palette_stage + (static_cast<usize>(palette_slot) << 6), 0);
    }
    const u16 walk = read_at<u16>(ops.game, kGameWalkFlagsOffset);
    write_at<u16>(ops.game, kGameWalkFlagsOffset, static_cast<u16>(walk & ~kAreaWalkBusyAll));
}

inline i32 scene_setup_party(const SceneSetupOps& ops, u32 scene) noexcept {
    const u8* const area_load = ops.get_area_loads()[ops.area_id];
    const auto* const scripts = read_at<const u8* const*>(area_load, kAreaLoadScripts14Offset);
    const u8* ids = scripts[static_cast<u8>(scene)];
    const u8 command = *ids++;
    const u8 count = static_cast<u8>(command & 0x0Fu);
    const u32 type = command & 0xC0u;
    if (type == 0u) {
        if (!match_scene_party_slots(ops, ids, count)) {
            return 1;
        }
        ids += count;
    } else if (type == 0x80u && ops.game[kGamePartySizeOffset] < count) {
        return 1;
    }
    place_scene_party_members(ops, ids);
    ids += count;
    const u8 flags = static_cast<u8>(command & 0x30u);
    if ((flags & 0x20u) != 0u) {
        write_at<u16>(ops.game, kGameFlagsOffset,
                      static_cast<u16>(read_at<u16>(ops.game, kGameFlagsOffset) | kGameFlagScrollLock));
    }
    if (flags == 0x30u) {
        ops.scroll_start_route(*ids);
    }
    write_at<u16>(ops.game, kGameFlagsOffset,
                  static_cast<u16>(read_at<u16>(ops.game, kGameFlagsOffset) | kGameFlagScriptActive));
    write_at<u16>(ops.game, kGameWalkFlagsOffset,
                  static_cast<u16>(read_at<u16>(ops.game, kGameWalkFlagsOffset) | kAreaWalkMapLoading));
    return 0;
}

struct ProjectVisibleOps {
    const u8* area_map = nullptr;
    const u8* cull_margins = nullptr;
    u8 area_draw_mode = 0u;
    u8 area_battle_sort_x = 0u;
    u8* grid_actor_count = nullptr;
    u8** grid_actors = nullptr;
    u8* (*get_self)() = nullptr;
    void (*read_value)() = nullptr;
    void (*gte_write)(i32 reg, u32 value) = nullptr;
    void (*gte_command)(u32 cmd) = nullptr;
    void (*capture_projection)(i32 count) = nullptr;
    u32 (*gte_read)(i32 reg) = nullptr;
};

inline void actor_project_visible(const ProjectVisibleOps& ops) noexcept {
    u8* const task = ops.get_self();
    const i32 pos_x = read_at<i32>(task, kActorPosXOffset);
    const i32 pos_y = read_at<i32>(task, kActorPosYOffset);
    const i32 dx = coord_int(pos_x) - read_at<i16>(ops.area_map, kAreaMapOriginXOffset);
    i32 dy = coord_int(pos_y) - read_at<i16>(ops.area_map, kAreaMapOriginYOffset);
    if ((pos_x & kHalfMask) != 0) {
        dy += 1;
    }
    const i32 sum = dx + dy;
    const u16 cell =
        static_cast<u16>((read_at<i32>(ops.get_self(), kActorPosYOffset) & kHalfMask) != 0 ? sum + 1 : sum);
    u8* actor = ops.get_self();
    task[kActorSortKeyOffset] = static_cast<u8>(cell & 0xFFu);
    task[kActorSortKeyOffset + 1u] = static_cast<u8>((cell >> 8) & 0xFFu);
    const auto* table = read_at<const u8*>(actor, kActorRange54Offset);
    const u16 key = static_cast<u16>((static_cast<i32>(cell) + static_cast<i8>(table[1])) << 8);
    u16 low = 0u;
    if (ops.area_draw_mode == kGfxLayerBattleScene) {
        const i32 sort_coord = ops.area_battle_sort_x != 0u ? read_at<i32>(actor, kActorPosXOffset)
                                                            : read_at<i32>(actor, kActorPosYOffset);
        low = static_cast<u16>((sort_coord >> 15) & 0xFF);
    } else {
        const u16 z_int = static_cast<u16>(coord_int(read_at<i32>(actor, kActorPosZOffset)));
        low = static_cast<u16>(((z_int >> 5) & 0xFFu) ^ 0x80u);
    }
    write_at<u16>(actor, kActorSortKeyOffset, static_cast<u16>(key | low));
    if ((read_at<const u8*>(ops.get_self(), kActorRange54Offset)[3] & 0x10u) == 0u) {
        ops.read_value();
    }

    u8* const view = ops.get_self();
    const u16 vx = static_cast<u16>((read_at<i32>(view, kActorPosXOffset) >> 9) - kAreaCoordOrigin);
    const u16 vy = static_cast<u16>((read_at<i32>(view, kActorPosYOffset) >> 9) - kAreaCoordOrigin);
    const u16 vz = static_cast<u16>(-coord_int(read_at<i32>(view, kActorPosZOffset)) / 2);
    ops.gte_write(0, static_cast<u32>(vx) | (static_cast<u32>(vy) << 16));
    ops.gte_write(1, static_cast<u32>(vz));
    ops.gte_command(0x180001u);
    ops.capture_projection(1);
    const u32 sxy = ops.gte_read(14);
    const i32 depth = static_cast<i32>(ops.gte_read(19)) >> 2;
    write_at<i32>(ops.get_self(), kActorScreenDepthOffset, depth);

    actor = ops.get_self();
    const i16 sx = static_cast<i16>(sxy & 0xFFFFu);
    const i16 sy = static_cast<i16>(sxy >> 16);
    write_at<i16>(actor, kActorScreenXOffset, sx);
    write_at<i16>(actor, kActorScreenYOffset, sy);
    const auto pad = static_cast<usize>((read_at<const u8*>(actor, kActorRange54Offset)[3] >> 3) & 1u);
    const u8* const m = ops.cull_margins + pad * 4u;
    const bool visible = sx <= static_cast<i32>(m[0]) + kScreenWidth && sx >= -static_cast<i32>(m[1]) &&
                         sy <= static_cast<i32>(m[2]) + kScreenHeight && sy >= -static_cast<i32>(m[3]);
    if (!visible) {
        u8* const self = ops.get_self();
        self[kActorFlagsOffset] = static_cast<u8>(self[kActorFlagsOffset] | kActorFlagCulled);
        return;
    }
    actor[kActorFlagsOffset] = static_cast<u8>(actor[kActorFlagsOffset] & ~kActorFlagCulled);
    const u8 count = *ops.grid_actor_count;
    if (count < kGridActorCapacity) {
        *ops.grid_actor_count = static_cast<u8>(count + 1u);
        ops.grid_actors[count] = ops.get_self();
    }
}

} // namespace bof3::area_scene_extra_ops
