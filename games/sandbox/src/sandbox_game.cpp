#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof3/sdk/game_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>

namespace {

using f32 = float;
using f64 = double;
using u32 = decltype(GameModuleApi::struct_size);
using usize = decltype(EngineDrawList::quad_count);

constexpr u32 kStateSchemaVersion = 1u;
constexpr u32 kStateMagic = 0x524F5631u; // "ROV1"
constexpr u32 kRolePlayer = 0u;
constexpr u32 kRoleBeacon = 1u;
constexpr u32 kBeaconCount = 6u;
constexpr usize kBodyCount = 1u + kBeaconCount;

constexpr f32 kFieldWidth = 100.0f;
constexpr f32 kFieldDepth = 70.0f;
constexpr f32 kDriveSpeed = 26.0f;
constexpr f32 kSpawnX = 12.0f;
constexpr f32 kSpawnZ = 35.0f;
constexpr f32 kCollectRadius = 5.0f;

constexpr std::array<f32, kBeaconCount> kBeaconX{38.0f, 80.0f, 88.0f, 60.0f, 22.0f, 48.0f};
constexpr std::array<f32, kBeaconCount> kBeaconZ{14.0f, 18.0f, 50.0f, 58.0f, 56.0f, 34.0f};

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

SandboxState* get_state(const EngineServices* services) {
    if (!engine_supports_play(services)) return nullptr;
    return static_cast<SandboxState*>(
        services->instance_storage(services->host, sizeof(SandboxState), alignof(SandboxState)));
}

RoverMotion* find_player(std::array<RoverMotion, kBodyCount>& bodies) {
    for (auto& motion : bodies) {
        if (motion.role == kRolePlayer) return &motion;
    }
    return nullptr;
}

const RoverMotion* find_player(const std::array<RoverMotion, kBodyCount>& bodies) {
    for (const auto& motion : bodies) {
        if (motion.role == kRolePlayer) return &motion;
    }
    return nullptr;
}

void init_bodies(std::array<RoverMotion, kBodyCount>& bodies) {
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

void rover_step(SandboxState& state, f64 dt) {
    auto* player = find_player(state.bodies);
    if (!player) return;

    EngineGameInput input{};
    if (state.services && state.services->read_input) {
        (void)state.services->read_input(state.services->host, &input);
    }
    const bool reset = (input.pressed_mask & ENGINE_INPUT_CONFIRM) != 0u;

    if (reset) {
        player->x = kSpawnX;
        player->z = kSpawnZ;
        player->vx = 0.0f;
        player->vz = 0.0f;
        ++player->resets;
    } else {
        f32 dx = 0.0f;
        f32 dz = 0.0f;
        if (input.held_mask & ENGINE_INPUT_LEFT) dx -= 1.0f;
        if (input.held_mask & ENGINE_INPUT_RIGHT) dx += 1.0f;
        if (input.held_mask & ENGINE_INPUT_UP) dz -= 1.0f;
        if (input.held_mask & ENGINE_INPUT_DOWN) dz += 1.0f;
        dx += input.move_x;
        dz += input.move_y;
        const f32 length = std::hypot(dx, dz);
        if (length > 1.0f) {
            dx /= length;
            dz /= length;
        }
        player->vx = dx * kDriveSpeed;
        player->vz = dz * kDriveSpeed;
        const f32 fdt = static_cast<f32>(dt);
        player->x = std::clamp(player->x + player->vx * fdt, 3.0f, kFieldWidth - 3.0f);
        player->z = std::clamp(player->z + player->vz * fdt, 3.0f, kFieldDepth - 3.0f);
    }

    constexpr f32 kCollectSq = kCollectRadius * kCollectRadius;
    u32 collected = 0u;
    for (auto& beacon : state.bodies) {
        if (beacon.role != kRoleBeacon) continue;
        if (reset) {
            beacon.state = 1u;
        } else if (beacon.state != 0u) {
            const f32 bx = beacon.x - player->x;
            const f32 bz = beacon.z - player->z;
            if (bx * bx + bz * bz <= kCollectSq) beacon.state = 0u;
        }
        if (beacon.state == 0u) ++collected;
    }
    player->state = collected;
    ++player->steps;
}

void rover_step_cb(f64 dt, void* user_data) {
    if (!user_data) return;
    rover_step(*static_cast<SandboxState*>(user_data), dt);
}

void render_rover(const EngineServices* services, const SandboxState& state) {
    EngineGameInput input{};
    if (!services->read_input(services->host, &input) || !input.width || !input.height) return;

    constexpr f32 field_x = 0.05f;
    constexpr f32 field_y = 266.0f / 1800.0f;
    constexpr f32 field_w = 0.90f;
    constexpr f32 field_h = 0.76f;

    const auto to_x = [&](f32 x) { return field_x + (x / kFieldWidth) * field_w; };
    const auto to_y = [&](f32 z) { return field_y + (z / kFieldDepth) * field_h; };

    std::array<EngineQuad, 96u> quads{};
    usize quad_count = 0u;
    const auto add_quad = [&](f32 x, f32 y, f32 w, f32 h, EngineColor color, u32 layer) {
        if (quad_count >= quads.size()) return;
        quads[quad_count++] = EngineQuad{x, y, w, h, color, layer};
    };

    add_quad(field_x - 0.014f, field_y - 0.014f, field_w + 0.028f, field_h + 0.028f,
             EngineColor{0.16f, 0.36f, 0.42f, 1.0f}, 0u);
    add_quad(field_x, field_y, field_w, field_h, EngineColor{0.055f, 0.10f, 0.115f, 1.0f}, 1u);
    for (u32 i = 1u; i < 8u; ++i) {
        const f32 t = static_cast<f32>(i) / 8.0f;
        add_quad(field_x + t * field_w - 0.0008f, field_y, 0.0016f, field_h, EngineColor{0.10f, 0.23f, 0.25f, 0.65f},
                 2u);
    }
    for (u32 i = 1u; i < 6u; ++i) {
        const f32 t = static_cast<f32>(i) / 6.0f;
        add_quad(field_x, field_y + t * field_h - 0.0008f, field_w, 0.0016f, EngineColor{0.10f, 0.23f, 0.25f, 0.65f},
                 2u);
    }

    const auto* player = find_player(state.bodies);
    const f32 pulse = 1.0f + 0.12f * std::sin(static_cast<f32>(player ? player->steps : 0u) * 0.12f);

    for (const auto& beacon : state.bodies) {
        if (beacon.role != kRoleBeacon || beacon.state == 0u) continue;
        const f32 cx = to_x(beacon.x);
        const f32 cy = to_y(beacon.z);
        const f32 half = 0.016f * pulse;
        add_quad(cx - half * 1.5f, cy - half * 1.5f, half * 3.0f, half * 3.0f, EngineColor{1.0f, 0.72f, 0.15f, 0.22f},
                 3u);
        add_quad(cx - half, cy - half, half * 2.0f, half * 2.0f, EngineColor{1.0f, 0.82f, 0.25f, 1.0f}, 4u);
        add_quad(cx - half * 0.45f, cy - half * 0.45f, half * 0.9f, half * 0.9f,
                 EngineColor{1.0f, 0.98f, 0.82f, 1.0f}, 5u);
    }

    std::array<EngineTriangle2D, 2u> triangles{};
    usize tri_count = 0u;
    if (player) {
        const f32 cx = to_x(player->x);
        const f32 cy = to_y(player->z);
        constexpr f32 body_w = 0.030f;
        constexpr f32 body_h = 0.020f;
        constexpr f32 wheel_w = 9.0f / 1280.0f;
        constexpr f32 wheel_h = 5.0f / 720.0f;
        const EngineColor dark{0.03f, 0.04f, 0.05f, 1.0f};
        add_quad(cx - body_w * 0.5f - 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx + body_w * 0.5f - wheel_w + 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx - body_w * 0.5f - 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx + body_w * 0.5f - wheel_w + 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx - body_w * 0.5f, cy - body_h * 0.5f, body_w, body_h, EngineColor{0.18f, 0.76f, 0.88f, 1.0f}, 7u);
        add_quad(cx - body_w * 0.18f, cy - body_h * 0.28f, body_w * 0.36f, body_h * 0.38f,
                 EngineColor{0.72f, 0.96f, 1.0f, 1.0f}, 8u);

        f32 sdx = player->vx / kFieldWidth * field_w;
        f32 sdz = player->vz / kFieldDepth * field_h;
        const f32 slen = std::hypot(sdx, sdz);
        if (slen < 0.0001f) {
            sdx = 0.0f;
            sdz = -1.0f;
        } else {
            sdx /= slen;
            sdz /= slen;
        }
        triangles[tri_count++] = EngineTriangle2D{
            EnginePoint2D{cx + sdx * 0.030f, cy + sdz * 0.042f},
            EnginePoint2D{cx - sdx * 0.010f - sdz * 0.012f, cy - sdz * 0.014f + sdx * 0.016f},
            EnginePoint2D{cx - sdx * 0.010f + sdz * 0.012f, cy - sdz * 0.014f - sdx * 0.016f},
            EngineColor{0.90f, 0.99f, 1.0f, 0.95f},
            9u,
        };
    }

    const EngineDrawList frame{
        EngineColor{0.035f, 0.055f, 0.075f, 1.0f},
        quads.data(),
        quad_count,
    };
    if (!services->draw_2d(services->host, &frame)) return;
    if (!engine_supports_frame_hud(services)) return;

    const u32 collected = player ? player->state : 0u;
    const bool cleared = collected >= kBeaconCount;
    char score_buf[32]{};
    std::snprintf(score_buf, sizeof(score_buf), "BEACONS %u/%u", collected, kBeaconCount);

    std::array<EngineLabel2D, 4u> labels{};
    usize label_count = 0u;
    labels[label_count++] =
        EngineLabel2D{0.05f, 0.03f, 0.038f, "HORIZON ROVER", EngineColor{0.60f, 0.95f, 1.0f, 1.0f}, 10u};
    labels[label_count++] =
        EngineLabel2D{0.74f, 0.03f, 0.032f, score_buf, EngineColor{1.0f, 0.86f, 0.38f, 1.0f}, 10u};
    labels[label_count++] = EngineLabel2D{0.05f, 0.93f, 0.024f, "ARROWS / WASD MOVE   CONFIRM RESET",
                                          EngineColor{0.72f, 0.84f, 0.90f, 0.9f}, 10u};
    if (cleared) {
        labels[label_count++] = EngineLabel2D{0.32f, 0.48f, 0.050f, "FIELD CLEAR - CONFIRM TO RESET",
                                              EngineColor{1.0f, 0.90f, 0.50f, 1.0f}, 11u};
    }

    const std::array<EngineCounter, 4u> counters{{
        {"beacons", static_cast<usize>(collected)},
        {"total_beacons", static_cast<usize>(kBeaconCount)},
        {"steps", static_cast<usize>(player ? player->steps : 0u)},
        {"resets", static_cast<usize>(player ? player->resets : 0u)},
    }};

    const EngineFrameHud hud{
        triangles.data(),
        tri_count,
        labels.data(),
        label_count,
        "Sandbox Rover",
        cleared ? "Field clear" : "Exploring",
        "Horizon Field",
        player ? player->x : 0.0f,
        0.0f,
        player ? player->z : 0.0f,
        counters.data(),
        counters.size(),
    };
    (void)services->submit_hud(services->host, &hud);
}

bool sandbox_on_load(const EngineServices* services, bool is_reload) {
    if (!engine_supports_play(services) || services->frame_index == nullptr) return false;
    SandboxState* storage = get_state(services);
    if (!storage) return false;

    auto* state = new (storage) SandboxState{};
    state->services = services;
    if (!is_reload) {
        init_bodies(state->bodies);
    }

    if (engine_supports_system_registration(services)) {
        if (!services->register_system(services->host, ENGINE_SIM_PHASE_SIM, "sandbox.rover_step", &rover_step_cb,
                                       state, 0)) {
            return false;
        }
        state->system_registered = true;
    }
    return true;
}

void sandbox_on_unload(const EngineServices*, bool) {}

void sandbox_on_tick(const EngineServices* services, f64 dt) {
    SandboxState* state = get_state(services);
    if (!state) return;
    if (!state->system_registered) {
        rover_step(*state, dt);
    }
}

void sandbox_on_render_extract(const EngineServices* services, f64) {
    const SandboxState* state = get_state(services);
    if (!state) return;
    render_rover(services, *state);
}

bool sandbox_serialize_state(const EngineServices* services, const EngineStateWriter* writer) {
    const SandboxState* state = get_state(services);
    if (!state || !writer || !writer->write) return false;
    SandboxSnapshot snap{};
    snap.magic = kStateMagic;
    snap.body_count = static_cast<u32>(state->bodies.size());
    snap.bodies = state->bodies;
    return writer->write(writer->ctx, kStateSchemaVersion, &snap, sizeof(snap));
}

bool sandbox_deserialize_state(const EngineServices* services, const EngineStateView* view) {
    if (!view || !view->data || view->schema_version != kStateSchemaVersion || view->size != sizeof(SandboxSnapshot)) {
        return false;
    }
    SandboxState* state = get_state(services);
    if (!state) return false;

    SandboxSnapshot snap{};
    std::memcpy(&snap, view->data, sizeof(snap));
    if (snap.magic != kStateMagic || snap.body_count != kBodyCount) return false;

    for (const auto& body : snap.bodies) {
        if (!std::isfinite(body.x) || !std::isfinite(body.z) || !std::isfinite(body.vx) || !std::isfinite(body.vz)) {
            return false;
        }
        if (body.role != kRolePlayer && body.role != kRoleBeacon) return false;
    }
    state->bodies = snap.bodies;
    return true;
}

constexpr GameModuleApi kSandboxModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    kStateSchemaVersion,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
        ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
    "sandbox.tc",
    "0.1.0",
    &sandbox_on_load,
    nullptr,
    &sandbox_on_unload,
    &sandbox_on_tick,
    &sandbox_on_render_extract,
    &sandbox_serialize_state,
    &sandbox_deserialize_state,
};

} // namespace

extern "C" {

// Legacy shared-registry symbols (engine_game_get_api / openbof3_game_get_api) are intentionally
// removed: no caller or test loads them explicitly from libsandbox_game.so, and GameHost always
// negotiates the flat C11 GameModuleApi entry point below.
OPENBOF3_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {
    return &kSandboxModuleApi;
}
}
