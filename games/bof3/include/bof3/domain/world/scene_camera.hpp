#pragma once

#include <bof3/domain/world/field_layout.hpp>

#include <algorithm>

namespace bof3::domain::world {

inline constexpr usize kGameWalkFlagsOffset = 0x3FEu;
inline constexpr usize kSaveAutoRunOffset = 0x7Eu;
inline constexpr usize kThread0SubstateOffset = 0x62u;
inline constexpr u8 kGameRequestAreaChange = 5u;
inline constexpr u8 kGameRequestSceneCamera = 9u;
inline constexpr u16 kPadStart = 0x0800u;

enum class SceneCameraMode : u8 {
    Idle = 1u,
    Walk = 2u,
    Ease = 3u,
};

struct SceneCameraContext {
    u8* self = nullptr;
    u8* game = nullptr;
    u8* sys_threads = nullptr;
    const u8* save_data = nullptr;
    i32* scroll_target_x = nullptr;
    i32* scroll_target_y = nullptr;
    i32* camera_height = nullptr;
    u16* camera_speed = nullptr;
    i16* camera_height_delta = nullptr;
    u16 pad_pressed = 0u;
    u16 game_input = 0u;
    u16 view_mask = 0u;
    u16 run_mask = 0u;
    const FacingOffset32* facing_step_offsets = nullptr;
    I32Fn get_input = nullptr;
    I32Fn step_walk = nullptr;
    VoidFn run_walk = nullptr;
    VoidFn check_walk_height = nullptr;
    VoidFn movement_update = nullptr;
};

inline void init_scene_camera(u8* self, u8* game) noexcept {
    u8* leader = game;
    write_at<u8>(self, kActorVarsOffset + 2u, 0u);
    write_at<u8>(self, kActorParamOffset, read_at<u8>(leader, kPartyMemberStatusFieldFlagsOffset));
    u8* current = read_at<u8*>(game, kGameCurrentOffset);
    write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
    write_at<i32>(self, kActorPosXOffset, read_at<i32>(leader, kActorPosXOffset));
    write_at<i32>(self, kActorPosYOffset, read_at<i32>(leader, kActorPosYOffset));
    write_at<i32>(self, kActorPosZOffset, read_at<i32>(leader, kActorPosZOffset));
    write_at<u8>(self, kActorModeOffset, static_cast<u8>(read_at<u8>(self, kActorModeOffset) + 1u));
}

inline void stop_scene_camera_actor(const SceneCameraContext& ctx) noexcept {
    write_at<u8>(ctx.self, kActorTimerOffset, 0u);
    write_at<i32>(ctx.self, kActorVelXOffset, 0);
    write_at<i32>(ctx.self, kActorVelYOffset, 0);
    write_at<i32>(ctx.self, kActorVelZOffset, 0);
    *ctx.camera_speed = 0u;
    *ctx.camera_height_delta = 0;
    write_at<u8>(ctx.self, kActorModeOffset, static_cast<u8>(SceneCameraMode::Idle));
}

inline void start_scene_camera_ease(u8* current, const SceneCameraContext& ctx) noexcept {
    i32 dx = abs_i32(*ctx.scroll_target_x - read_at<i32>(current, kActorPosXOffset));
    const i32 dy = abs_i32(*ctx.scroll_target_y - read_at<i32>(current, kActorPosYOffset));
    *ctx.camera_speed = 0x20u;
    *ctx.scroll_target_x = read_at<i32>(current, kActorPosXOffset);
    *ctx.scroll_target_y = read_at<i32>(current, kActorPosYOffset);
    dx = std::max(dx, dy);
    const auto steps = static_cast<u8>(static_cast<u32>(dx) >> 13);
    const auto rise = static_cast<i16>(read_at<i16>(current, kActorPosZIntOffset) - *ctx.camera_height);
    *ctx.camera_height_delta = steps != 0u ? static_cast<i16>(rise / steps) : i16{0};
    write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
    write_at<u8>(ctx.self, kActorFlagsOffset,
                 static_cast<u8>(read_at<u8>(ctx.self, kActorFlagsOffset) | kActorFlagHidden));
    write_at<u8>(ctx.self, kActorModeOffset, static_cast<u8>(SceneCameraMode::Ease));
}

inline void step_scene_camera_walk(u8* current, const SceneCameraContext& ctx) {
    const auto dir = read_at<u8>(ctx.self, kActorDirectionOffset);
    const i32 dx = abs_i32(read_at<i32>(ctx.game, kActorPosXOffset) -
                           (read_at<i32>(ctx.self, kActorPosXOffset) + ctx.facing_step_offsets[dir].x));
    const i32 dy = abs_i32(read_at<i32>(ctx.game, kActorPosYOffset) -
                           (read_at<i32>(ctx.self, kActorPosYOffset) + ctx.facing_step_offsets[dir].y));
    const auto req = read_at<u8>(ctx.sys_threads, kThread0RequestOffset);
    if (dx > (6 << 16) || dy > (6 << 16) || req == kGameRequestAreaChange) {
        stop_scene_camera_actor(ctx);
        return;
    }
    const auto auto_run = read_at<u8>(ctx.save_data, kSaveAutoRunOffset);
    const bool run_held = (ctx.game_input & ctx.run_mask) != 0u;
    const bool running = run_held ? (auto_run != 1u) : (auto_run != 0u);
    write_at<u8>(current, kPartyMemberFieldCounterOffset, running ? 4u : 3u);
    ctx.run_walk();
    ctx.check_walk_height();
    write_at<u8>(ctx.self, kActorTimerOffset, static_cast<u8>(read_at<u8>(ctx.self, kActorTimerOffset) - 1u));
    ctx.movement_update();
    write_at<u8>(ctx.self, kActorModeOffset, static_cast<u8>(SceneCameraMode::Walk));
}

inline void update_scene_camera(const SceneCameraContext& ctx) {
    u8* current = read_at<u8*>(ctx.game, kGameCurrentOffset);
    if ((ctx.pad_pressed & kPadStart) != 0u) {
        start_scene_camera_ease(current, ctx);
        return;
    }
    if ((ctx.game_input & ctx.view_mask) != 0u) {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        write_at<u16>(ctx.sys_threads, kThread0SubstateOffset,
                      static_cast<u16>(read_at<u16>(ctx.sys_threads, kThread0SubstateOffset) + 1u));
        write_at<u8>(ctx.self, kActorModeOffset, static_cast<u8>(SceneCameraMode::Idle));
        write_at<u8>(ctx.self, kActorStepOffset, 0u);
        return;
    }
    if ((ctx.get_input() & 0xFF) == 0) {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        stop_scene_camera_actor(ctx);
    } else if (ctx.step_walk() == 0) {
        step_scene_camera_walk(current, ctx);
    } else {
        write_at<u8>(current, kPartyMemberFieldCounterOffset, 3u);
        write_at<u8>(ctx.self, kActorTimerOffset, 0u);
        write_at<u8>(ctx.self, kActorModeOffset, static_cast<u8>(SceneCameraMode::Idle));
    }
    write_at<u8>(ctx.sys_threads, kThread0RequestOffset, kGameRequestSceneCamera);
    write_at<u16>(ctx.game, kGameWalkFlagsOffset,
                  static_cast<u16>(read_at<u16>(ctx.game, kGameWalkFlagsOffset) & 0x1Fu));
}

} // namespace bof3::domain::world
