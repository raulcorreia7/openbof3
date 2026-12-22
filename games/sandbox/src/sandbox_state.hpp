#pragma once

#include <openbof/sdk/game_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace sandbox {

using f32 = float;
using f64 = double;
using u32 = decltype(GameModuleApi::struct_size);
using usize = decltype(EngineDrawList::quad_count);

inline constexpr u32 kStateSchemaVersion = 1u;
inline constexpr u32 kStateMagic = 0x524F5631u; // "ROV1"
inline constexpr u32 kRolePlayer = 0u;
inline constexpr u32 kRoleBeacon = 1u;
inline constexpr u32 kBeaconCount = 6u;
inline constexpr usize kBodyCount = 1u + kBeaconCount;

inline constexpr f32 kFieldWidth = 100.0f;
inline constexpr f32 kFieldDepth = 70.0f;
inline constexpr f32 kDriveSpeed = 26.0f;
inline constexpr f32 kSpawnX = 12.0f;
inline constexpr f32 kSpawnZ = 35.0f;
inline constexpr f32 kCollectRadius = 5.0f;

inline constexpr std::array<f32, kBeaconCount> kBeaconX{38.0f, 80.0f, 88.0f, 60.0f, 22.0f, 48.0f};
inline constexpr std::array<f32, kBeaconCount> kBeaconZ{14.0f, 18.0f, 50.0f, 58.0f, 56.0f, 34.0f};

struct RoverMotion {
    f32 x = 0.0f;
    f32 z = 0.0f;
    f32 vx = 0.0f;
    f32 vz = 0.0f;
    u32 steps = 0u;
    u32 role = kRolePlayer;
    u32 state = 0u;
    u32 resets = 0u;
};

struct SandboxSnapshot {
    u32 magic = kStateMagic;
    u32 body_count = static_cast<u32>(kBodyCount);
    std::array<RoverMotion, kBodyCount> bodies{};
};

struct SandboxState {
    const EngineServices* services = nullptr;
    bool system_registered = false;
    std::array<RoverMotion, kBodyCount> bodies{};
};

static_assert(std::is_trivially_copyable_v<RoverMotion>);
static_assert(std::is_trivially_copyable_v<SandboxSnapshot>);

inline SandboxState* get_state(const EngineServices* services) {
    if (!engine_supports_play(services)) return nullptr;
    return static_cast<SandboxState*>(
        services->instance_storage(services->host, sizeof(SandboxState), alignof(SandboxState)));
}

inline RoverMotion* find_player(std::array<RoverMotion, kBodyCount>& bodies) {
    for (auto& motion : bodies) {
        if (motion.role == kRolePlayer) return &motion;
    }
    return nullptr;
}

inline const RoverMotion* find_player(const std::array<RoverMotion, kBodyCount>& bodies) {
    for (const auto& motion : bodies) {
        if (motion.role == kRolePlayer) return &motion;
    }
    return nullptr;
}

inline void init_bodies(std::array<RoverMotion, kBodyCount>& bodies) {
    bodies = {};
    RoverMotion player{};
    player.x = kSpawnX;
    player.z = kSpawnZ;
    player.role = kRolePlayer;
    bodies[0] = player;

    for (u32 i = 0u; i < kBeaconCount; ++i) {
        RoverMotion beacon{};
        beacon.x = kBeaconX[i];
        beacon.z = kBeaconZ[i];
        beacon.role = kRoleBeacon;
        beacon.state = 1u;
        bodies[1u + i] = beacon;
    }
}

inline void apply_drive_input(RoverMotion& player, const EngineGameInput& input, bool reset, f64 dt) {
    if (reset) {
        player.x = kSpawnX;
        player.z = kSpawnZ;
        player.vx = 0.0f;
        player.vz = 0.0f;
        ++player.resets;
        return;
    }
    f32 dx = input.move_x;
    f32 dz = input.move_y;
    if (input.held_mask & ENGINE_INPUT_LEFT) dx -= 1.0f;
    if (input.held_mask & ENGINE_INPUT_RIGHT) dx += 1.0f;
    if (input.held_mask & ENGINE_INPUT_UP) dz -= 1.0f;
    if (input.held_mask & ENGINE_INPUT_DOWN) dz += 1.0f;
    const f32 length = std::hypot(dx, dz);
    if (length > 1.0f) {
        dx /= length;
        dz /= length;
    }
    player.vx = dx * kDriveSpeed;
    player.vz = dz * kDriveSpeed;
    const f32 fdt = static_cast<f32>(dt);
    player.x = std::clamp(player.x + player.vx * fdt, 3.0f, kFieldWidth - 3.0f);
    player.z = std::clamp(player.z + player.vz * fdt, 3.0f, kFieldDepth - 3.0f);
}

inline u32 update_beacons(std::array<RoverMotion, kBodyCount>& bodies, const RoverMotion& player, bool reset) {
    constexpr f32 kCollectSq = kCollectRadius * kCollectRadius;
    u32 collected = 0u;
    for (auto& beacon : bodies) {
        if (beacon.role != kRoleBeacon) continue;
        if (reset) {
            beacon.state = 1u;
        } else if (beacon.state != 0u) {
            const f32 bx = beacon.x - player.x;
            const f32 bz = beacon.z - player.z;
            if (bx * bx + bz * bz <= kCollectSq) beacon.state = 0u;
        }
        if (beacon.state == 0u) ++collected;
    }
    return collected;
}

inline void rover_step(SandboxState& state, f64 dt) {
    auto* player = find_player(state.bodies);
    if (!player) return;

    EngineGameInput input{};
    if (state.services && state.services->read_input) {
        (void)state.services->read_input(state.services->host, &input);
    }
    const bool reset = (input.pressed_mask & ENGINE_INPUT_CONFIRM) != 0u;
    apply_drive_input(*player, input, reset, dt);
    player->state = update_beacons(state.bodies, *player, reset);
    ++player->steps;
}

inline void rover_step_cb(f64 dt, void* user_data) {
    if (!user_data) return;
    rover_step(*static_cast<SandboxState*>(user_data), dt);
}

} // namespace sandbox
