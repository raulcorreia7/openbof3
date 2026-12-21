#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace sandbox_game {

using engine::f32;
using engine::u32;

constexpr u32 kRolePlayer = 0u;

struct RoverMotion {
    f32 x = 0.0f;
    f32 z = 0.0f;
    f32 vx = 0.0f;
    f32 vz = 0.0f;
    u32 steps = 0;
    u32 role = kRolePlayer;
    u32 state = 0;
    u32 resets = 0;
};

static_assert(std::is_trivially_copyable_v<RoverMotion>);

} // namespace sandbox_game

namespace {

using namespace engine::types;
using namespace engine::core::literals;
using namespace engine::sim;
using engine::core::Str;
using engine::core::StrId;
using engine::sim::FieldDesc;
using engine::sim::FieldKind;
using engine::sim::SchemaDesc;
using engine::sim::SimPhase;
using sandbox_game::kRolePlayer;
using sandbox_game::RoverMotion;

constexpr u32 kRoleBeacon = 1u;
constexpr u32 kBeaconCount = 6u;
constexpr f32 kFieldWidth = 100.0f;
constexpr f32 kFieldDepth = 70.0f;
constexpr f32 kDriveSpeed = 26.0f;
constexpr f32 kSpawnX = 12.0f;
constexpr f32 kSpawnZ = 35.0f;
constexpr f32 kCollectRadius = 5.0f;

constexpr f32 kBeaconX[kBeaconCount] = {38.0f, 80.0f, 88.0f, 60.0f, 22.0f, 48.0f};
constexpr f32 kBeaconZ[kBeaconCount] = {14.0f, 18.0f, 50.0f, 58.0f, 56.0f, 34.0f};

RoverMotion* find_player(const auto& view) {
    for (auto entity : view) {
        auto& motion = view.template get<RoverMotion>(entity);
        if (motion.role == kRolePlayer) return &motion;
    }
    return nullptr;
}

void rover_step(void* reg_ptr, f64 dt, void*) {
    auto& reg = *static_cast<entt::registry*>(reg_ptr);
    auto view = reg.view<RoverMotion>();
    auto* player = find_player(view);
    if (!player) return;

    const HostBridge* bridge = reg.ctx().find<HostBridge>();
    InputSnapshot input{};
    if (bridge) input = bridge->input;
    const bool reset = (input.pressed_mask & HostInputConfirm) != 0u;

    if (reset) {
        player->x = kSpawnX;
        player->z = kSpawnZ;
        player->vx = 0.0f;
        player->vz = 0.0f;
        ++player->resets;
    } else {
        f32 dx = 0.0f;
        f32 dz = 0.0f;
        if (input.held_mask & HostInputLeft) dx -= 1.0f;
        if (input.held_mask & HostInputRight) dx += 1.0f;
        if (input.held_mask & HostInputUp) dz -= 1.0f;
        if (input.held_mask & HostInputDown) dz += 1.0f;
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
    for (auto entity : view) {
        auto& beacon = view.get<RoverMotion>(entity);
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

void render_rover(HostBridge& bridge, entt::registry& reg) {
    auto& frame = bridge.frame;
    constexpr f32 field_x = 0.05f;
    constexpr f32 field_y = 266.0f / 1800.0f;
    constexpr f32 field_w = 0.90f;
    constexpr f32 field_h = 0.76f;

    const auto to_x = [&](f32 x) { return field_x + (x / kFieldWidth) * field_w; };
    const auto to_y = [&](f32 z) { return field_y + (z / kFieldDepth) * field_h; };

    frame.clear_color = Vec4{0.035f, 0.055f, 0.075f, 1.0f};
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.audio_triggers.clear();
    frame.counters.clear();
    frame.quads.reserve(96u);
    frame.triangles.reserve(2u);
    frame.labels.reserve(5u);
    frame.counters.reserve(4u);

    const auto add_quad = [&](f32 x, f32 y, f32 w, f32 h, Vec4 color, u32 layer) {
        frame.quads.push_back(RenderQuad2D{x, y, w, h, color, 0.0f, layer, BlendMode::Alpha});
    };

    add_quad(field_x - 0.014f, field_y - 0.014f, field_w + 0.028f, field_h + 0.028f, Vec4{0.16f, 0.36f, 0.42f, 1.0f},
             0u);
    add_quad(field_x, field_y, field_w, field_h, Vec4{0.055f, 0.10f, 0.115f, 1.0f}, 1u);
    for (u32 i = 1u; i < 8u; ++i) {
        const f32 t = static_cast<f32>(i) / 8.0f;
        add_quad(field_x + t * field_w - 0.0008f, field_y, 0.0016f, field_h, Vec4{0.10f, 0.23f, 0.25f, 0.65f}, 2u);
    }
    for (u32 i = 1u; i < 6u; ++i) {
        const f32 t = static_cast<f32>(i) / 6.0f;
        add_quad(field_x, field_y + t * field_h - 0.0008f, field_w, 0.0016f, Vec4{0.10f, 0.23f, 0.25f, 0.65f}, 2u);
    }

    const auto view = reg.view<RoverMotion>();
    const auto* player = find_player(view);
    const f32 pulse = 1.0f + 0.12f * std::sin(static_cast<f32>(player ? player->steps : 0u) * 0.12f);

    for (auto entity : view) {
        const auto& beacon = view.get<RoverMotion>(entity);
        if (beacon.role != kRoleBeacon || beacon.state == 0u) continue;
        const f32 cx = to_x(beacon.x);
        const f32 cy = to_y(beacon.z);
        const f32 half = 0.016f * pulse;
        add_quad(cx - half * 1.5f, cy - half * 1.5f, half * 3.0f, half * 3.0f, Vec4{1.0f, 0.72f, 0.15f, 0.22f}, 3u);
        add_quad(cx - half, cy - half, half * 2.0f, half * 2.0f, Vec4{1.0f, 0.82f, 0.25f, 1.0f}, 4u);
        add_quad(cx - half * 0.45f, cy - half * 0.45f, half * 0.9f, half * 0.9f, Vec4{1.0f, 0.98f, 0.82f, 1.0f}, 5u);
    }

    if (player) {
        const f32 cx = to_x(player->x);
        const f32 cy = to_y(player->z);
        constexpr f32 body_w = 0.030f;
        constexpr f32 body_h = 0.020f;
        constexpr f32 wheel_w = 9.0f / 1280.0f;
        constexpr f32 wheel_h = 5.0f / 720.0f;
        const Vec4 dark{0.03f, 0.04f, 0.05f, 1.0f};
        add_quad(cx - body_w * 0.5f - 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx + body_w * 0.5f - wheel_w + 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx - body_w * 0.5f - 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx + body_w * 0.5f - wheel_w + 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
        add_quad(cx - body_w * 0.5f, cy - body_h * 0.5f, body_w, body_h, Vec4{0.18f, 0.76f, 0.88f, 1.0f}, 7u);
        add_quad(cx - body_w * 0.18f, cy - body_h * 0.28f, body_w * 0.36f, body_h * 0.38f,
                 Vec4{0.72f, 0.96f, 1.0f, 1.0f}, 8u);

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
        RenderTriangle arrow{};
        arrow.a = Vec2{cx + sdx * 0.030f, cy + sdz * 0.042f};
        arrow.b = Vec2{cx - sdx * 0.010f - sdz * 0.012f, cy - sdz * 0.014f + sdx * 0.016f};
        arrow.c = Vec2{cx - sdx * 0.010f + sdz * 0.012f, cy - sdz * 0.014f - sdx * 0.016f};
        arrow.rgba = Vec4{0.90f, 0.99f, 1.0f, 0.95f};
        arrow.layer = 9u;
        frame.triangles.push_back(arrow);
    }

    const u32 collected = player ? player->state : 0u;
    const bool cleared = collected >= kBeaconCount;
    frame.active_mode = "Sandbox Rover";
    frame.status_banner = cleared ? "Field clear" : "Exploring";
    frame.location = "Horizon Field";
    frame.position = player ? Vec3{player->x, 0.0f, player->z} : Vec3{};
    frame.media_selection = 0u;
    frame.stop_media = false;
    frame.counters.emplace_back("beacons", static_cast<usize>(collected));
    frame.counters.emplace_back("total_beacons", static_cast<usize>(kBeaconCount));
    frame.counters.emplace_back("steps", static_cast<usize>(player ? player->steps : 0u));
    frame.counters.emplace_back("resets", static_cast<usize>(player ? player->resets : 0u));

    frame.labels.push_back(
        RenderLabel{0.05f, 0.03f, 0.038f, Str{"HORIZON ROVER"}, Vec4{0.60f, 0.95f, 1.0f, 1.0f}, 10u});
    const Str score = "BEACONS " + std::to_string(collected) + "/" + std::to_string(kBeaconCount);
    frame.labels.push_back(RenderLabel{0.74f, 0.03f, 0.032f, score, Vec4{1.0f, 0.86f, 0.38f, 1.0f}, 10u});
    frame.labels.push_back(RenderLabel{0.05f, 0.93f, 0.024f, Str{"ARROWS / WASD MOVE   CONFIRM RESET"},
                                       Vec4{0.72f, 0.84f, 0.90f, 0.9f}, 10u});
    if (cleared) {
        frame.labels.push_back(RenderLabel{0.32f, 0.48f, 0.050f, Str{"FIELD CLEAR - CONFIRM TO RESET"},
                                           Vec4{1.0f, 0.90f, 0.50f, 1.0f}, 11u});
    }
}

bool sandbox_on_load(const EngineApi* api, bool is_reload) {
    engine::sim::bind_game_meta_context(api);

    SchemaDesc schema{};
    schema.fields = {
        FieldDesc{"x", "x"_id, offsetof(RoverMotion, x), sizeof(f32), FieldKind::F32},
        FieldDesc{"z", "z"_id, offsetof(RoverMotion, z), sizeof(f32), FieldKind::F32},
        FieldDesc{"vx", "vx"_id, offsetof(RoverMotion, vx), sizeof(f32), FieldKind::F32},
        FieldDesc{"vz", "vz"_id, offsetof(RoverMotion, vz), sizeof(f32), FieldKind::F32},
        FieldDesc{"steps", "steps"_id, offsetof(RoverMotion, steps), sizeof(u32), FieldKind::U32},
        FieldDesc{"role", "role"_id, offsetof(RoverMotion, role), sizeof(u32), FieldKind::U32},
        FieldDesc{"state", "state"_id, offsetof(RoverMotion, state), sizeof(u32), FieldKind::U32},
        FieldDesc{"resets", "resets"_id, offsetof(RoverMotion, resets), sizeof(u32), FieldKind::U32},
    };

    if (!engine::sim::register_game_component<RoverMotion>(api, StrId{"sandbox.rover_motion"}, "RoverMotion", schema)) {
        return false;
    }

    if (!is_reload) {
        auto& reg = *static_cast<entt::registry*>(api->registry);
        const auto player = reg.create();
        RoverMotion motion{};
        motion.x = kSpawnX;
        motion.z = kSpawnZ;
        motion.role = kRolePlayer;
        reg.emplace<RoverMotion>(player, motion);
        for (u32 i = 0u; i < kBeaconCount; ++i) {
            const auto beacon = reg.create();
            RoverMotion beacon_motion{};
            beacon_motion.x = kBeaconX[i];
            beacon_motion.z = kBeaconZ[i];
            beacon_motion.role = kRoleBeacon;
            beacon_motion.state = 1u;
            reg.emplace<RoverMotion>(beacon, beacon_motion);
        }
    }

    return engine::sim::register_game_system(api, SimPhase::Sim, StrId{"sandbox.rover_step"}, &rover_step);
}

void sandbox_on_unload(const EngineApi*, bool) {}

void sandbox_on_tick(const EngineApi* api, f64) {
    if (api == nullptr || api->registry == nullptr) return;
    auto& reg = *static_cast<entt::registry*>(api->registry);
    auto* bridge = reg.ctx().find<HostBridge>();
    if (!bridge || !bridge->width || !bridge->height) return;
    bridge->frame.reload_safe = true;
    render_rover(*bridge, reg);
}

const GameApi kSandboxApi{
    ENGINE_GAME_API_VERSION, static_cast<u32>(sizeof(GameApi)), "sandbox.tc", &sandbox_on_load, &sandbox_on_unload,
    &sandbox_on_tick,
};

} // namespace

extern "C" {

const GameApi* engine_game_get_api(void) {
    return &kSandboxApi;
}

const GameApi* openbof3_game_get_api(void) {
    return &kSandboxApi;
}
}
