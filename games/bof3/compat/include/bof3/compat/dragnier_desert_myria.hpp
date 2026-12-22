#pragma once

#include <bof3/compat/desert_triggers.hpp>
#include <bof3/compat/dragnier_triggers.hpp>
#include <bof3/compat/myria_triggers.hpp>

namespace bof3::compat {

#ifdef COMPAT_NATIVE_DRAGNIER_DESERT_MYRIA
extern "C" {
struct compat_endgame_result {
    u32 scene;
    u32 sub_step;
    u32 set_flag;
    u32 setup_party;
    u32 script_var0;
    i32 blocks_step;
    i32 script_active;
};

struct compat_endgame_result compat_dragnier_step(u32 area_id, u32 room, u32 facing, u32 leader_id, i32 colony_event_45,
                                                  i32 x, i32 y, u64 flags);
struct compat_endgame_result compat_dragnier_arrive(u32 area_id, u32 room, i32 x, i32 y, u64 flags);
struct compat_endgame_result compat_desert_step(u32 area_id, u32 room, i32 on_oasis_sand_cell, i32 x, i32 y, u64 flags);
struct compat_endgame_result compat_desert_arrive(u32 area_id, u32 room, i32 dream_event_7a, i32 x, i32 y, u64 flags);
struct compat_endgame_result compat_myria_step(u32 area_id, u32 room, i32 station_event_81, i32 x, i32 y, u64 flags);
struct compat_endgame_result compat_myria_arrive(u32 area_id, i32 x, i32 y, u64 flags);
}

inline EndgameTrigger to_endgame_trigger(const compat_endgame_result& raw) noexcept {
    return {raw.scene,       raw.sub_step,         raw.set_flag,          raw.setup_party,
            raw.script_var0, raw.blocks_step != 0, raw.script_active != 0};
}

inline EndgameTrigger dragnier_step(u32 area_id, u32 room, u32 facing, u32 leader_id, bool colony_event_45, f32 x,
                                    f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(
        compat_dragnier_step(area_id, room, facing, leader_id, colony_event_45 ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger dragnier_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(compat_dragnier_arrive(area_id, room, fx, fy, flags));
}

inline EndgameTrigger desert_step(u32 area_id, u32 room, bool on_oasis_sand_cell, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(compat_desert_step(area_id, room, on_oasis_sand_cell ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger desert_arrive(u32 area_id, u32 room, bool dream_event_7a, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(compat_desert_arrive(area_id, room, dream_event_7a ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger myria_step(u32 area_id, u32 room, bool station_event_81, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(compat_myria_step(area_id, room, station_event_81 ? 1 : 0, fx, fy, flags));
}

inline EndgameTrigger myria_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    i32 fx = 0;
    i32 fy = 0;
    if (!endgame_to_fixed(x, fx) || !endgame_to_fixed(y, fy)) return {};
    return to_endgame_trigger(compat_myria_arrive(area_id, fx, fy, flags));
}
#else
constexpr EndgameTrigger dragnier_step(u32 area_id, u32 room, u32 facing, u32 leader_id, bool colony_event_45, f32 x,
                                       f32 y, u64 flags) noexcept {
    return portable_dragnier_step(area_id, room, facing, leader_id, colony_event_45, x, y, flags);
}
constexpr EndgameTrigger dragnier_arrive(u32 area_id, u32 room, f32 x, f32 y, u64 flags) noexcept {
    return portable_dragnier_arrive(area_id, room, x, y, flags);
}
constexpr EndgameTrigger desert_step(u32 area_id, u32 room, bool on_oasis_sand_cell, f32 x, f32 y, u64 flags) noexcept {
    return portable_desert_step(area_id, room, on_oasis_sand_cell, x, y, flags);
}
constexpr EndgameTrigger desert_arrive(u32 area_id, u32 room, bool dream_event_7a, f32 x, f32 y, u64 flags) noexcept {
    return portable_desert_arrive(area_id, room, dream_event_7a, x, y, flags);
}
constexpr EndgameTrigger myria_step(u32 area_id, u32 room, bool station_event_81, f32 x, f32 y, u64 flags) noexcept {
    return portable_myria_step(area_id, room, station_event_81, x, y, flags);
}
constexpr EndgameTrigger myria_arrive(u32 area_id, f32 x, f32 y, u64 flags) noexcept {
    return portable_myria_arrive(area_id, x, y, flags);
}
#endif

} // namespace bof3::compat
