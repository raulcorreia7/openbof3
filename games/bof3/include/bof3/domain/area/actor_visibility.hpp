#pragma once

#include <bof3/domain/area/scene_extra_layout.hpp>

namespace bof3::area_scene_extra_ops {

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
