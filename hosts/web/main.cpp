#include <engine/core/audio_ramp.hpp>
#include <engine/core/audio_resampler.hpp>
#include <engine/core/constants.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/chunked_source.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#include "platform.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
  #include <emscripten/emscripten.h>
  #define WEB_HOST_KEEPALIVE EMSCRIPTEN_KEEPALIVE
#else
  #define WEB_HOST_KEEPALIVE
#endif

#if defined(ENGINE_WEB_HAS_STATIC_GAME_MODULE)
extern "C" const contract::GameModuleContract* engine_game_module_get_api(void);
#endif

namespace {

using core::byte;
using core::f32;
using core::f64;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

constexpr u32 kWebSessionSchemaVersion = 1u;
constexpr usize kWebRewindCapacity = 600u;
constexpr Vec4 kDefaultClearColor{0.06f, 0.09f, 0.13f, 1.0f};

struct WebVertex {
    Vec3 pos{};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
};
static_assert(sizeof(WebVertex) == 28u);
static_assert(offsetof(WebVertex, pos) == 0u);
static_assert(offsetof(WebVertex, color) == 12u);

enum class SessionPhase : u8 {
    Title = 0,
    Field = 1,
    Battle = 2,
    Menu = 3,
};

[[nodiscard]] core::StrView PhaseName(SessionPhase phase) noexcept {
    switch (phase) {
    case SessionPhase::Title:
        return "title";
    case SessionPhase::Field:
        return "field";
    case SessionPhase::Battle:
        return "battle";
    case SessionPhase::Menu:
        return "menu";
    }
    return "field";
}

[[nodiscard]] Vec2 InputAxes(u32 mask) noexcept {
    const auto axis = [mask](u32 positive, u32 negative) noexcept {
        return ((mask & positive) != 0u ? 1.0f : 0.0f) - ((mask & negative) != 0u ? 1.0f : 0.0f);
    };
    return {axis(sim::HostInputRight, sim::HostInputLeft), axis(sim::HostInputDown, sim::HostInputUp)};
}

[[nodiscard]] SessionPhase ConfirmTransition(SessionPhase phase) noexcept {
    switch (phase) {
    case SessionPhase::Title:
    case SessionPhase::Battle:
        return SessionPhase::Field;
    case SessionPhase::Field:
        return SessionPhase::Battle;
    case SessionPhase::Menu:
        return SessionPhase::Menu;
    }
    return phase;
}

struct WebActor {
    u32 id = 0u;
    Vec3 position{};
    Vec2 size{1.2f, 1.8f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    f32 heading = 0.0f;
    u32 hp = 100u;
    u32 max_hp = 100u;
    bool player_controlled = false;
};

struct WebSessionSnapshot {
    u64 tick = 0u;
    u32 phase = 0u;
    u32 input_mask = 0u;
    Vec3 camera_target{};
    Vec3 camera_angles{};
    f32 camera_distance = 12.0f;
    std::array<Vec3, 4u> actor_positions{};
    std::array<u32, 4u> actor_hp{};
};

struct WebSceneSession {
    SessionPhase phase = SessionPhase::Field;
    u32 prev_input_mask = 0u;
    Vec3 camera_target{0.0f, 0.5f, 0.0f};
    Vec3 camera_angles{-0.48f, 0.0f, 0.35f};
    f32 camera_distance = 12.5f;
    std::vector<WebActor> actors;

    void Reset() {
        phase = SessionPhase::Field;
        prev_input_mask = 0u;
        camera_target = {0.0f, 0.5f, 0.0f};
        camera_angles = {-0.48f, 0.0f, 0.35f};
        camera_distance = 12.5f;
        actors = {
            WebActor{.id = 1u,
                     .position = {0.0f, 0.0f, 0.0f},
                     .size = {1.15f, 1.85f},
                     .color = {0.28f, 0.62f, 0.96f, 1.0f},
                     .hp = 120u,
                     .max_hp = 120u,
                     .player_controlled = true},
            WebActor{.id = 2u,
                     .position = {-2.2f, 0.0f, -1.4f},
                     .size = {1.05f, 1.70f},
                     .color = {0.92f, 0.72f, 0.32f, 1.0f},
                     .hp = 98u,
                     .max_hp = 110u,
                     .player_controlled = false},
            WebActor{.id = 3u,
                     .position = {3.2f, 0.0f, -2.1f},
                     .size = {1.10f, 1.75f},
                     .color = {0.34f, 0.82f, 0.56f, 1.0f},
                     .hp = 105u,
                     .max_hp = 105u,
                     .player_controlled = false},
            WebActor{.id = 4u,
                     .position = {2.4f, 0.0f, 2.2f},
                     .size = {1.25f, 1.90f},
                     .color = {0.88f, 0.34f, 0.34f, 1.0f},
                     .hp = 140u,
                     .max_hp = 140u,
                     .player_controlled = false},
        };
    }

    void Step(u64 tick, u32 input_mask, core::StrView active_preset, sim::RenderFrameOutput& frame) {
        if (actors.empty()) Reset();

        const u32 pressed = input_mask & ~prev_input_mask;
        prev_input_mask = input_mask;
        AdvancePhase(pressed);
        MoveActors(tick, InputAxes(input_mask));
        FollowHero();
        EmitFrame(active_preset, frame);
    }

    void AdvancePhase(u32 pressed) noexcept {
        if ((pressed & sim::HostInputMenu) != 0u) {
            phase = (phase == SessionPhase::Menu) ? SessionPhase::Field : SessionPhase::Menu;
        } else if ((pressed & sim::HostInputConfirm) != 0u) {
            phase = ConfirmTransition(phase);
        } else if ((pressed & sim::HostInputCancel) != 0u && phase == SessionPhase::Menu) {
            phase = SessionPhase::Field;
        }
    }

    void MoveActors(u64 tick, Vec2 move) {
        if (phase != SessionPhase::Field && phase != SessionPhase::Battle) return;
        const f32 dt = static_cast<f32>(core::kFixedSimDt);
        constexpr f32 kHeroSpeed = 4.2f;
        WebActor& hero = actors[0];
        hero.position.x = std::clamp(hero.position.x + move.x * kHeroSpeed * dt, -7.0f, 7.0f);
        hero.position.z = std::clamp(hero.position.z + move.y * kHeroSpeed * dt, -7.0f, 7.0f);
        if (std::abs(move.x) > 0.01f || std::abs(move.y) > 0.01f) {
            hero.heading = std::atan2(move.x, move.y);
        }
        if (actors.size() > 1u) {
            const f32 follow = std::min(1.0f, 2.5f * dt);
            actors[1].position.x += (hero.position.x - 1.6f - actors[1].position.x) * follow;
            actors[1].position.z += (hero.position.z - 1.2f - actors[1].position.z) * follow;
        }
        if (actors.size() > 3u) {
            const f32 patrol_angle = static_cast<f32>(tick) * 0.015f;
            actors[3].position.x = 2.8f + 1.1f * std::cos(patrol_angle);
            actors[3].position.z = 1.6f + 0.9f * std::sin(patrol_angle);
        }
    }

    void FollowHero() noexcept {
        const Vec3 desired_target{actors[0].position.x, 0.5f, actors[0].position.z};
        camera_target += (desired_target - camera_target) * 0.14f;
        camera_angles.z = (phase == SessionPhase::Battle) ? 0.62f : 0.35f;
        camera_distance = (phase == SessionPhase::Battle) ? 10.5f : 12.5f;
    }

    void EmitFrame(core::StrView active_preset, sim::RenderFrameOutput& frame) const {
        frame.world_meshes.clear();
        frame.world_sprites.clear();
        frame.quads.clear();
        frame.triangles.clear();
        frame.labels.clear();
        frame.counters.clear();

        frame.camera.active = true;
        frame.camera.target = camera_target;
        frame.camera.angles = camera_angles;
        frame.camera.distance = camera_distance;
        frame.camera.focal_length = 1.55f;
        frame.camera.near_plane = 0.1f;
        frame.camera.far_plane = 120.0f;
        frame.camera.allow_widescreen = true;

        const Vec4 bg =
            (phase == SessionPhase::Battle)
                ? Vec4{0.08f, 0.06f, 0.10f, 1.0f}
                : ((phase == SessionPhase::Menu) ? Vec4{0.05f, 0.07f, 0.11f, 1.0f} : Vec4{0.06f, 0.09f, 0.13f, 1.0f});
        frame.clear_color = bg;
        frame.environment.clear_color = bg;
        frame.environment.ambient_color = {0.36f, 0.38f, 0.42f, 1.0f};
        frame.environment.sun_direction = {0.42f, 0.82f, 0.39f};
        frame.environment.sun_color = {1.0f, 0.96f, 0.90f, 1.0f};
        frame.environment.hd_lighting = (active_preset != "vanilla");
        frame.environment.presentation_phase = static_cast<u8>(phase);
        frame.active_mode = core::Str{PhaseName(phase)};
        frame.position = actors.empty() ? Vec3{} : actors[0].position;

        // 1. 3D ground checkerboard mesh (4x4 tiles, 16 quads = 32 triangles).
        sim::SceneMesh ground{};
        ground.layer = 1u;
        ground.depth_test = true;
        ground.depth_write = true;
        constexpr int kGridHalf = 4;
        constexpr f32 kTileSize = 2.0f;
        for (int gz = -kGridHalf; gz < kGridHalf; ++gz) {
            for (int gx = -kGridHalf; gx < kGridHalf; ++gx) {
                const bool alt = ((gx + gz) & 1) != 0;
                const Vec4 col = alt ? Vec4{0.21f, 0.28f, 0.24f, 1.0f} : Vec4{0.17f, 0.23f, 0.20f, 1.0f};
                const f32 x0 = static_cast<f32>(gx) * kTileSize;
                const f32 z0 = static_cast<f32>(gz) * kTileSize;
                const f32 x1 = x0 + kTileSize;
                const f32 z1 = z0 + kTileSize;
                const u32 base = static_cast<u32>(ground.vertices.size());
                ground.vertices.push_back(
                    {.position = {x0, 0.0f, z0}, .uv = {0, 0}, .color = col, .normal = {0, 1, 0}});
                ground.vertices.push_back(
                    {.position = {x1, 0.0f, z0}, .uv = {1, 0}, .color = col, .normal = {0, 1, 0}});
                ground.vertices.push_back(
                    {.position = {x1, 0.0f, z1}, .uv = {1, 1}, .color = col, .normal = {0, 1, 0}});
                ground.vertices.push_back(
                    {.position = {x0, 0.0f, z1}, .uv = {0, 1}, .color = col, .normal = {0, 1, 0}});
                ground.indices.insert(ground.indices.end(), {base, base + 1u, base + 2u, base, base + 2u, base + 3u});
            }
        }
        frame.world_meshes.push_back(std::move(ground));

        // 2. 3D raised landmark pedestal mesh (casts depth/silhouette contrast against terrain).
        sim::SceneMesh monolith{};
        monolith.layer = 1u;
        monolith.depth_test = true;
        monolith.depth_write = true;
        const auto add_box = [&](Vec3 center, Vec3 half_ext, Vec4 top_col, Vec4 side_col) {
            const f32 x0 = center.x - half_ext.x;
            const f32 x1 = center.x + half_ext.x;
            const f32 y0 = center.y - half_ext.y;
            const f32 y1 = center.y + half_ext.y;
            const f32 z0 = center.z - half_ext.z;
            const f32 z1 = center.z + half_ext.z;
            const auto add_quad = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 n, Vec4 c) {
                const u32 base = static_cast<u32>(monolith.vertices.size());
                monolith.vertices.push_back({.position = p0, .color = c, .normal = n});
                monolith.vertices.push_back({.position = p1, .color = c, .normal = n});
                monolith.vertices.push_back({.position = p2, .color = c, .normal = n});
                monolith.vertices.push_back({.position = p3, .color = c, .normal = n});
                monolith.indices.insert(monolith.indices.end(),
                                        {base, base + 1u, base + 2u, base, base + 2u, base + 3u});
            };
            add_quad({x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1}, {0, 1, 0}, top_col);
            add_quad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0, 1}, side_col);
            add_quad({x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0, -1}, side_col);
            add_quad({x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {1, 0, 0}, side_col);
            add_quad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {-1, 0, 0}, side_col);
        };
        add_box({-3.5f, 0.9f, -3.5f}, {0.75f, 0.9f, 0.75f}, {0.56f, 0.60f, 0.66f, 1.0f}, {0.34f, 0.37f, 0.43f, 1.0f});
        add_box({3.8f, 0.65f, -3.2f}, {0.9f, 0.65f, 0.6f}, {0.52f, 0.50f, 0.44f, 1.0f}, {0.32f, 0.30f, 0.27f, 1.0f});
        frame.world_meshes.push_back(std::move(monolith));

        // 3. 3D world sprites for live actors.
        for (const WebActor& actor : actors) {
            frame.world_sprites.push_back(sim::SceneSprite{
                .position = actor.position,
                .size = actor.size,
                .pivot = {0.5f, 1.0f},
                .color = actor.color,
                .texture_id = actor.id,
                .layer = 2u,
                .world_space = true,
            });
        }

        // 4. 2D HUD overlays (status card + HP gauges + minimap).
        frame.quads.push_back(
            {.x = 0.02f, .y = 0.02f, .w = 0.28f, .h = 0.12f, .rgba = {0.04f, 0.06f, 0.10f, 0.82f}, .layer = 10u});
        for (usize i = 0u; i < std::min<usize>(actors.size(), 3u); ++i) {
            const f32 row_y = 0.036f + static_cast<f32>(i) * 0.032f;
            const f32 frac =
                actors[i].max_hp > 0u ? static_cast<f32>(actors[i].hp) / static_cast<f32>(actors[i].max_hp) : 0.0f;
            frame.quads.push_back(
                {.x = 0.035f, .y = row_y, .w = 0.24f, .h = 0.018f, .rgba = {0.14f, 0.17f, 0.22f, 0.92f}, .layer = 11u});
            frame.quads.push_back({.x = 0.035f,
                                   .y = row_y,
                                   .w = 0.24f * std::clamp(frac, 0.0f, 1.0f),
                                   .h = 0.018f,
                                   .rgba = actors[i].color,
                                   .layer = 12u});
        }

        // Minimap backdrop + player marker in top-right corner.
        frame.quads.push_back(
            {.x = 0.84f, .y = 0.02f, .w = 0.14f, .h = 0.18f, .rgba = {0.04f, 0.06f, 0.10f, 0.78f}, .layer = 10u});
        if (!actors.empty()) {
            const f32 nx = std::clamp((actors[0].position.x + 8.0f) / 16.0f, 0.05f, 0.95f);
            const f32 nz = std::clamp((actors[0].position.z + 8.0f) / 16.0f, 0.05f, 0.95f);
            frame.quads.push_back({.x = 0.84f + nx * 0.13f,
                                   .y = 0.02f + nz * 0.17f,
                                   .w = 0.012f,
                                   .h = 0.016f,
                                   .rgba = {0.95f, 0.92f, 0.35f, 1.0f},
                                   .layer = 12u});
        }

        frame.labels.push_back(sim::RenderLabel{
            .x = 0.035f,
            .y = 0.92f,
            .height = 0.035f,
            .text = core::Str{PhaseName(phase)},
            .rgba = {0.92f, 0.95f, 1.0f, 1.0f},
            .layer = 12u,
        });
        frame.counters.emplace_back("entities", actors.size() + 2u);
        frame.counters.emplace_back("actors", actors.size());
    }

    [[nodiscard]] WebSessionSnapshot CaptureSnapshot(u64 tick, u32 input_mask) const noexcept {
        WebSessionSnapshot snap{};
        snap.tick = tick;
        snap.phase = static_cast<u32>(phase);
        snap.input_mask = input_mask;
        snap.camera_target = camera_target;
        snap.camera_angles = camera_angles;
        snap.camera_distance = camera_distance;
        for (usize i = 0u; i < std::min<usize>(actors.size(), snap.actor_positions.size()); ++i) {
            snap.actor_positions[i] = actors[i].position;
            snap.actor_hp[i] = actors[i].hp;
        }
        return snap;
    }

    void ApplySnapshot(const WebSessionSnapshot& snap) {
        if (actors.empty()) Reset();
        phase = snap.phase <= static_cast<u32>(SessionPhase::Menu) ? static_cast<SessionPhase>(snap.phase)
                                                                   : SessionPhase::Field;
        prev_input_mask = snap.input_mask;
        camera_target = snap.camera_target;
        camera_angles = snap.camera_angles;
        camera_distance = snap.camera_distance;
        for (usize i = 0u; i < std::min<usize>(actors.size(), snap.actor_positions.size()); ++i) {
            actors[i].position = snap.actor_positions[i];
            actors[i].hp = snap.actor_hp[i];
        }
    }
};

struct WebCameraBasis {
    Vec3 eye{0.0f, 6.0f, 12.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 forward{0.0f, 0.0f, -1.0f};
    f32 focal_x = 1.5f;
    f32 focal_y = 2.0f;
    f32 near_plane = 0.1f;
    f32 far_plane = 120.0f;
};

using core::math::Cross;
using core::math::Dot;
using core::math::SafeNormalize;

[[nodiscard]] WebCameraBasis BuildWebCameraBasis(const sim::SceneCamera& cam, u32 width, u32 height) noexcept {
    WebCameraBasis out{};
    const f32 pitch = cam.angles.x;
    const f32 yaw = cam.angles.z;
    const f32 cp = std::cos(pitch);
    const f32 sp = std::sin(pitch);
    const f32 cy = std::cos(yaw);
    const f32 sy = std::sin(yaw);

    const Vec3 forward = SafeNormalize(Vec3{-sy * cp, sp, -cy * cp}, Vec3{0.0f, -0.4f, -0.9165f});
    const Vec3 right = SafeNormalize(Cross(forward, Vec3{0.0f, 1.0f, 0.0f}), Vec3{1.0f, 0.0f, 0.0f});
    const Vec3 up = SafeNormalize(Cross(right, forward), Vec3{0.0f, 1.0f, 0.0f});
    const f32 dist = cam.distance > 0.05f ? cam.distance : 12.0f;

    out.forward = forward;
    out.right = right;
    out.up = up;
    out.eye = {cam.target.x - forward.x * dist, cam.target.y - forward.y * dist, cam.target.z - forward.z * dist};
    const f32 aspect = static_cast<f32>(std::max(1u, width)) / static_cast<f32>(std::max(1u, height));
    out.focal_y = cam.focal_length > 0.1f ? cam.focal_length : 1.55f;
    out.focal_x = out.focal_y / std::max(0.25f, aspect);
    out.near_plane = std::max(0.05f, cam.near_plane);
    out.far_plane = std::max(out.near_plane + 1.0f, cam.far_plane);
    return out;
}

[[nodiscard]] bool ProjectWorldPoint(const WebCameraBasis& cam, Vec3 world_pos, Vec3& out_ndc) noexcept {
    const Vec3 rel{world_pos.x - cam.eye.x, world_pos.y - cam.eye.y, world_pos.z - cam.eye.z};
    const f32 vz = Dot(rel, cam.forward);
    if (vz <= cam.near_plane) return false;
    const f32 vx = Dot(rel, cam.right);
    const f32 vy = Dot(rel, cam.up);
    out_ndc.x = (vx * cam.focal_x) / vz;
    out_ndc.y = (vy * cam.focal_y) / vz;
    out_ndc.z = std::clamp((vz - cam.near_plane) / (cam.far_plane - cam.near_plane), 0.0f, 1.0f);
    return true;
}

void AppendQuadNdc(std::vector<WebVertex>& out, f32 x, f32 y, f32 w, f32 h, f32 z, Vec4 color) {
    const f32 x0 = x * 2.0f - 1.0f;
    const f32 x1 = (x + w) * 2.0f - 1.0f;
    const f32 y0 = 1.0f - y * 2.0f;
    const f32 y1 = 1.0f - (y + h) * 2.0f;
    out.push_back(WebVertex{{x0, y0, z}, color});
    out.push_back(WebVertex{{x1, y0, z}, color});
    out.push_back(WebVertex{{x1, y1, z}, color});
    out.push_back(WebVertex{{x0, y0, z}, color});
    out.push_back(WebVertex{{x1, y1, z}, color});
    out.push_back(WebVertex{{x0, y1, z}, color});
}

constexpr usize kWebBlendModeCount = 4u;

struct WebDrawBatch {
    u32 first_vertex = 0u;
    u32 vertex_count = 0u;
    u32 blend_mode = 0u; // 0=Alpha, 1=Additive, 2=Subtractive, 3=QuarterAdditive
};
static_assert(sizeof(WebDrawBatch) == 12u);

struct WebFrameProjectionStats {
    u32 draw_calls = 0u;
    u32 mesh_count = 0u;
    u32 sprite_count = 0u;
    u32 quad_count = 0u;
    u32 ui_count = 0u;
    u32 vertex_count = 0u;
};

struct WebAudioStream {
    static constexpr u32 kDefaultSampleRateHz = 48000u;
    static constexpr u32 kMinSampleRateHz = 8000u;
    static constexpr u32 kMaxSampleRateHz = 192000u;
    static constexpr u32 kChannels = 2u;
    static constexpr usize kRingCapacityFrames = 32768u;
    static constexpr usize kRingMask = kRingCapacityFrames - 1u;
    static constexpr usize kDrainScratchFrames = 4096u;

    std::vector<f32> ring;
    std::vector<f32> drain_scratch;
    core::audio::CosineRampEnvelope ramp{};
    core::audio::AdaptiveRingResampler resampler{};
    u32 output_sample_rate = kDefaultSampleRateHz;
    usize read_pos = 0u;
    usize write_pos = 0u;
    usize buffered_frames = 0u;
    f64 phase_l = 0.0;
    f64 phase_r = 0.0;
    f64 chime_phase = 0.0;
    f32 chime_env = 0.0f;
    f32 last_master_gain = 1.0f;
    bool last_mono = false;
    bool real_pcm_active = false;
    bool paused = false;
    bool muted = false;

    void Reset();
    void SetOutputSampleRate(u32 hz) noexcept;
    [[nodiscard]] u32 OutputSampleRate() const noexcept { return output_sample_rate; }
    void SetPaused(bool next_paused) noexcept { paused = next_paused; }
    void SetMuted(bool next_muted) noexcept { muted = next_muted; }
    void StepTick(sim::RenderFrameOutput& frame, SessionPhase phase, u32 pressed_mask);
    [[nodiscard]] u32 AvailableFrames() const noexcept {
        return real_pcm_active ? resampler.AvailableOutputFrames() : static_cast<u32>(buffered_frames);
    }
    [[nodiscard]] u32 Drain(float* out_interleaved, u32 max_frames) noexcept;
};

void WebAudioStream::Reset() {
    ring.assign(kRingCapacityFrames * kChannels, 0.0f);
    drain_scratch.assign(kDrainScratchFrames * kChannels, 0.0f);
    ramp.Configure(output_sample_rate);
    ramp.TriggerFadeIn(1.0f);
    resampler.Configure(output_sample_rate, output_sample_rate, 0.0f);
    read_pos = 0u;
    write_pos = 0u;
    buffered_frames = 0u;
    phase_l = 0.0;
    phase_r = 0.0;
    chime_phase = 0.0;
    chime_env = 0.0f;
    last_master_gain = 1.0f;
    last_mono = false;
    real_pcm_active = false;
}

void WebAudioStream::SetOutputSampleRate(u32 hz) noexcept {
    const u32 clamped = std::clamp(hz, kMinSampleRateHz, kMaxSampleRateHz);
    if (clamped == output_sample_rate) return;
    output_sample_rate = clamped;
    ramp.Configure(output_sample_rate);
    resampler.SetOutputSampleRate(output_sample_rate);
}

void RenderWebDemoAudioTick(WebAudioStream& s, const sim::RenderFrameOutput& frame, SessionPhase phase,
                            u32 pressed_mask) {
    s.ramp.SetTarget((s.paused || s.muted) ? 0.0f : s.last_master_gain);
    const bool chime_on = !frame.audio_commands.empty() ||
                          ((pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel | sim::HostInputMenu)) != 0u);
    if (chime_on) s.chime_env = 0.14f;

    const u32 frames = std::max<u32>(1u, static_cast<u32>(std::llround(static_cast<f64>(s.output_sample_rate) / 60.0)));
    const f64 base_hz = (phase == SessionPhase::Battle) ? 164.81 : ((phase == SessionPhase::Menu) ? 196.0 : 130.81);
    const f64 inv_sr = (2.0 * std::numbers::pi) / static_cast<f64>(s.output_sample_rate);
    const f64 step_l = base_hz * inv_sr;
    const f64 step_r = (base_hz * 1.498307) * inv_sr;
    const f64 step_chime = 523.25 * inv_sr;
    constexpr f32 kAmbientGain = 0.035f;
    constexpr f32 kChimeDecay = 0.9992f;

    for (u32 i = 0u; i < frames; ++i) {
        const f32 chime = static_cast<f32>(std::sin(s.chime_phase)) * s.chime_env;
        f32 l = static_cast<f32>(std::sin(s.phase_l)) * kAmbientGain + chime;
        f32 r = static_cast<f32>(std::sin(s.phase_r)) * kAmbientGain + chime * 0.9f;
        if (frame.audio_mix.mono) l = r = 0.5f * (l + r);
        s.ramp.ProcessStereoFrame(l, r);

        s.phase_l = std::fmod(s.phase_l + step_l, 2.0 * std::numbers::pi);
        s.phase_r = std::fmod(s.phase_r + step_r, 2.0 * std::numbers::pi);
        s.chime_phase = std::fmod(s.chime_phase + step_chime, 2.0 * std::numbers::pi);
        s.chime_env = (s.chime_env * kChimeDecay < 1e-5f) ? 0.0f : (s.chime_env * kChimeDecay);

        if (s.buffered_frames >= WebAudioStream::kRingCapacityFrames) {
            s.read_pos = (s.read_pos + 1u) & WebAudioStream::kRingMask;
            --s.buffered_frames;
        }
        s.ring[s.write_pos * WebAudioStream::kChannels] = l;
        s.ring[s.write_pos * WebAudioStream::kChannels + 1u] = r;
        s.write_pos = (s.write_pos + 1u) & WebAudioStream::kRingMask;
        ++s.buffered_frames;
    }
}

void WebAudioStream::StepTick(sim::RenderFrameOutput& frame, SessionPhase phase, u32 pressed_mask) {
    if (ring.empty()) Reset();
    const f32 mix_master = std::clamp(frame.audio_mix.master, 0.0f, 1.0f);
    last_master_gain = mix_master > 0.0f ? mix_master : 1.0f;
    last_mono = frame.audio_mix.mono;

    if (frame.pcm_sample_rate > 0u) {
        real_pcm_active = true;
        resampler.SetSourceSampleRate(frame.pcm_sample_rate);
        resampler.SetOutputSampleRate(output_sample_rate);
        const u32 pcm_frames = static_cast<u32>(frame.pcm_buffer.size() / kChannels);
        if (pcm_frames > 0u) (void)resampler.PushS16(frame.pcm_buffer.data(), pcm_frames);
        frame.pcm_buffer.clear();
        return;
    }
    if (!real_pcm_active) RenderWebDemoAudioTick(*this, frame, phase, pressed_mask);
}

u32 WebAudioStream::Drain(float* out_interleaved, u32 max_frames) noexcept {
    if (ring.empty() || max_frames == 0u) return 0u;
    float* dst = out_interleaved;
    u32 limit = max_frames;
    if (dst == nullptr) {
        if (drain_scratch.empty()) return 0u;
        dst = drain_scratch.data();
        limit = std::min<u32>(limit, static_cast<u32>(drain_scratch.size() / kChannels));
    }
    if (real_pcm_active) {
        const u32 to_pull = std::min(limit, resampler.AvailableOutputFrames());
        if (to_pull == 0u) return 0u;
        resampler.Pull(dst, to_pull, paused, muted, last_master_gain);
        if (last_mono) {
            for (u32 i = 0u; i < to_pull; ++i) {
                const f32 mid =
                    0.5f * (dst[static_cast<usize>(i) * kChannels] + dst[static_cast<usize>(i) * kChannels + 1u]);
                dst[static_cast<usize>(i) * kChannels] = mid;
                dst[static_cast<usize>(i) * kChannels + 1u] = mid;
            }
        }
        return to_pull;
    }
    if (buffered_frames == 0u) return 0u;
    const u32 to_copy = static_cast<u32>(std::min<usize>(limit, buffered_frames));
    for (u32 i = 0u; i < to_copy; ++i) {
        dst[static_cast<usize>(i) * kChannels] = ring[read_pos * kChannels];
        dst[static_cast<usize>(i) * kChannels + 1u] = ring[read_pos * kChannels + 1u];
        read_pos = (read_pos + 1u) & kRingMask;
    }
    buffered_frames -= to_copy;
    return to_copy;
}

struct WebRuntime {
    std::unique_ptr<rhi::Device> device;
    std::array<rhi::PipelineHandle, kWebBlendModeCount> blend_psos{};
    rhi::BufferHandle vertex_buffer{};
    usize vertex_buffer_capacity = 0u;
    io::Vfs vfs;
    core::RNGHub rng{};
    sim::SimRuntime runtime;
    std::unique_ptr<sim::GameHost> host;
    sim::DevCommandRegistry dev_registry{};
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = kWebRewindCapacity}};
    WebSceneSession builtin_session{};
    WebAudioStream audio_stream{};
    std::vector<WebVertex> frame_vertices;
    std::vector<WebDrawBatch> frame_batches;
    std::array<f32, 4u> frame_clear_color{0.06f, 0.09f, 0.13f, 1.0f};
    WebFrameProjectionStats frame_stats{};

    u32 width = core::kDefaultViewportWidth;
    u32 height = core::kDefaultViewportHeight;
    u32 input_mask = 0u;
    u32 prev_input_mask = 0u;
    u64 ticks = 0u;
    u32 packs_mounted = 0u;
    u64 bytes_streamed = 0u;
    usize stream_chunk_size = io::ChunkedRangeSource::kDefaultChunkSize;

    std::string backend_name{"webgl2"};
    bool webgpu_supported = false;
    bool webgpu_active = false;
    bool wgsl_ready = false;
    bool game_module_loaded = false;

    std::string staged_scene;
    std::string active_slice;
    std::string active_state_id;
    std::string active_preset{"hd2d"};
    std::string active_aspect{"16:9"};
    std::string state_digest;
    bool playing_slice = false;
    bool state_loaded = false;
    bool snapshot_ok = false;
    bool idbfs_mounted = false;
    std::string last_error;
    std::string status_json;
    std::string embed_reply_json;
    std::string dev_reply_json;
};

core::memory::HeapBox<WebRuntime> g_runtime;

[[nodiscard]] bool ModuleActive(const WebRuntime& rt) noexcept {
    return rt.game_module_loaded && rt.host && rt.host->IsLoaded();
}

void ReloadStaticGameModule(WebRuntime& rt) {
#ifdef ENGINE_WEB_HAS_STATIC_GAME_MODULE
    if (!rt.host) return;
    rt.game_module_loaded = rt.host->LoadStatic(&engine_game_module_get_api);
    if (!rt.game_module_loaded) {
        rt.last_error = "static game module failed to initialize; running built-in web scene";
    }
#else
    (void)rt;
#endif
}

bool is_archive_extension(const std::filesystem::path& path) {
    const std::string ext = path.extension().string();
    return ext == ".zip" || ext == ".ZIP" || ext == ".pk4" || ext == ".PK4";
}

bool WebVfsStat(void* ctx, core::cstr path, u64* out_size, bool* out_dir, bool* out_exists) {
    if (ctx == nullptr) return false;
    return sim::VfsStatSnapshot(*static_cast<const io::Vfs*>(ctx), path, out_size, out_dir, out_exists);
}

bool WebVfsRead(void* ctx, core::cstr path, u8* out, usize capacity, usize* out_size) {
    if (ctx == nullptr) return false;
    return sim::VfsReadSnapshot(*static_cast<const io::Vfs*>(ctx), path, out, capacity, out_size);
}

bool WebVfsReadRange(void* ctx, core::cstr path, u64 offset, u8* out, usize capacity, usize* out_size) {
    if (ctx == nullptr) return false;
    return sim::VfsReadRangeSnapshot(*static_cast<const io::Vfs*>(ctx), path, offset, out, capacity, out_size);
}

constexpr std::array<usize, 6u> kQuadCornerOrder{0u, 1u, 2u, 0u, 2u, 3u};

struct WebLighting {
    Vec3 sun_dir{0.42f, 0.82f, 0.39f};
    Vec3 ambient{0.36f, 0.38f, 0.42f};
    Vec4 sun_color{1.0f};
};

[[nodiscard]] WebLighting ResolveLighting(const sim::SceneEnvironment& env) noexcept {
    return WebLighting{
        .sun_dir = SafeNormalize(env.sun_direction, Vec3{0.42f, 0.82f, 0.39f}),
        .ambient = Vec3{env.ambient_color.x, env.ambient_color.y, env.ambient_color.z},
        .sun_color = env.sun_color,
    };
}

[[nodiscard]] u32 ResolveWebBlendMode(sim::BlendMode blend, bool semi_transparent, u8 abr_mode) noexcept {
    if (blend == sim::BlendMode::Additive || (semi_transparent && abr_mode == 1u)) return 1u;
    if (blend == sim::BlendMode::Subtractive || (semi_transparent && abr_mode == 2u)) return 2u;
    if (blend == sim::BlendMode::QuarterAdditive || (semi_transparent && abr_mode == 3u)) return 3u;
    return 0u;
}

[[nodiscard]] Vec4 ApplyAbrColor(Vec4 color, u32 blend_mode) noexcept {
    if (blend_mode == 3u) return Vec4{color.x, color.y, color.z, std::min(color.w, 1.0f) * 0.25f};
    return color;
}

void RecordDrawBatch(std::vector<WebDrawBatch>& batches, u32 first_vertex, u32 count, u32 blend_mode) {
    if (count == 0u) return;
    if (!batches.empty() && batches.back().blend_mode == blend_mode &&
        batches.back().first_vertex + batches.back().vertex_count == first_vertex) {
        batches.back().vertex_count += count;
        return;
    }
    batches.push_back(WebDrawBatch{.first_vertex = first_vertex, .vertex_count = count, .blend_mode = blend_mode});
}

[[nodiscard]] Vec4 ShadeVertex(const WebLighting& light, const sim::SceneVertex& v, u32 blend_mode) noexcept {
    // Bypass opaque ambient/sun lighting on ABR emissive/subtractive batches so additive effects
    // preserve full sRGB luminance and overbright brilliance.
    if (blend_mode != 0u) return ApplyAbrColor(v.color, blend_mode);
    const f32 ndl = std::max(0.0f, Dot(SafeNormalize(v.normal, Vec3{0.0f, 1.0f, 0.0f}), light.sun_dir)) * 0.72f;
    const auto channel = [ndl](f32 albedo, f32 ambient, f32 sun) noexcept {
        return std::min(1.0f, albedo * std::min(1.35f, ambient + sun * ndl));
    };
    return Vec4{channel(v.color.x, light.ambient.x, light.sun_color.x),
                channel(v.color.y, light.ambient.y, light.sun_color.y),
                channel(v.color.z, light.ambient.z, light.sun_color.z), v.color.w};
}

struct WebMeshProjector {
    WebCameraBasis cam{};
    WebLighting light{};
    std::vector<WebVertex>* out = nullptr;
    std::vector<WebDrawBatch>* batches = nullptr;

    void Triangle(const sim::SceneVertex& a, const sim::SceneVertex& b, const sim::SceneVertex& c,
                  u32 blend_mode) const {
        std::array<Vec3, 3u> ndc{};
        if (!ProjectWorldPoint(cam, a.position, ndc[0]) || !ProjectWorldPoint(cam, b.position, ndc[1]) ||
            !ProjectWorldPoint(cam, c.position, ndc[2])) {
            return;
        }
        const u32 first = static_cast<u32>(out->size());
        out->push_back(WebVertex{ndc[0], ShadeVertex(light, a, blend_mode)});
        out->push_back(WebVertex{ndc[1], ShadeVertex(light, b, blend_mode)});
        out->push_back(WebVertex{ndc[2], ShadeVertex(light, c, blend_mode)});
        RecordDrawBatch(*batches, first, 3u, blend_mode);
    }

    void Mesh(const sim::SceneMesh& mesh) const {
        const auto& verts = mesh.vertices;
        const u32 blend_mode = ResolveWebBlendMode(mesh.blend, mesh.semi_transparent, mesh.abr_mode);
        if (mesh.indices.empty()) {
            for (usize i = 0u; i + 2u < verts.size(); i += 3u) {
                Triangle(verts[i], verts[i + 1u], verts[i + 2u], blend_mode);
            }
            return;
        }
        for (usize i = 0u; i + 2u < mesh.indices.size(); i += 3u) {
            const u32 i0 = mesh.indices[i];
            const u32 i1 = mesh.indices[i + 1u];
            const u32 i2 = mesh.indices[i + 2u];
            if (std::max({i0, i1, i2}) < verts.size()) {
                Triangle(verts[i0], verts[i1], verts[i2], blend_mode);
            }
        }
    }
};

struct ProjectedBillboard {
    f32 depth = 0.0f;
    std::array<Vec3, 4u> corners{}; // top-left, top-right, bottom-right, bottom-left
    Vec4 color{};
    u32 blend_mode = 0u;
};

[[nodiscard]] std::optional<ProjectedBillboard> ProjectBillboard(const WebCameraBasis& cam,
                                                                 const sim::SceneSprite& sp) noexcept {
    const f32 half_w = sp.size.x * 0.5f;
    const f32 top = sp.size.y - sp.pivot.y * sp.size.y;
    const Vec3 side{cam.right.x * half_w, 0.0f, cam.right.z * half_w};
    const Vec3 up_top{0.0f, top, 0.0f};
    const Vec3 up_bottom{0.0f, top - sp.size.y, 0.0f};
    const std::array<Vec3, 4u> world{
        sp.position - side + up_top,
        sp.position + side + up_top,
        sp.position + side + up_bottom,
        sp.position - side + up_bottom,
    };
    const u32 blend_mode = ResolveWebBlendMode(sp.blend, sp.semi_transparent, sp.abr_mode);
    ProjectedBillboard bb{.color = ApplyAbrColor(sp.color, blend_mode), .blend_mode = blend_mode};
    for (usize i = 0u; i < world.size(); ++i) {
        if (!ProjectWorldPoint(cam, world[i], bb.corners[i])) return std::nullopt;
        bb.depth += 0.25f * bb.corners[i].z;
    }
    return bb;
}

// Back-to-front sorted 3D actor billboards.
void AppendBillboards(const WebCameraBasis& cam, const std::vector<sim::SceneSprite>& sprites,
                      std::vector<WebVertex>& out, std::vector<WebDrawBatch>& batches) {
    std::vector<ProjectedBillboard> billboards;
    billboards.reserve(sprites.size());
    for (const sim::SceneSprite& sp : sprites) {
        if (!sp.world_space) continue;
        if (const auto bb = ProjectBillboard(cam, sp)) billboards.push_back(*bb);
    }
    std::ranges::sort(billboards, std::ranges::greater{}, &ProjectedBillboard::depth);
    for (const ProjectedBillboard& bb : billboards) {
        const u32 first = static_cast<u32>(out.size());
        for (const usize corner : kQuadCornerOrder) {
            out.push_back(WebVertex{bb.corners[corner], bb.color});
        }
        RecordDrawBatch(batches, first, static_cast<u32>(kQuadCornerOrder.size()), bb.blend_mode);
    }
}

[[nodiscard]] Vec3 ScreenToNdc(Vec2 p, f32 z) noexcept {
    return {p.x * 2.0f - 1.0f, 1.0f - p.y * 2.0f, std::clamp(z, 0.0f, 1.0f)};
}

void AppendScreenOverlays(const sim::RenderFrameOutput& frame, std::vector<WebVertex>& out,
                          std::vector<WebDrawBatch>& batches) {
    for (const sim::RenderTriangle& tri : frame.triangles) {
        const u32 blend_mode = ResolveWebBlendMode(tri.blend, false, 0u);
        const u32 first = static_cast<u32>(out.size());
        out.push_back(WebVertex{ScreenToNdc(tri.a, tri.z_a), ApplyAbrColor(tri.rgba, blend_mode)});
        out.push_back(WebVertex{ScreenToNdc(tri.b, tri.z_b),
                                ApplyAbrColor(tri.has_vertex_colors ? tri.rgba_b : tri.rgba, blend_mode)});
        out.push_back(WebVertex{ScreenToNdc(tri.c, tri.z_c),
                                ApplyAbrColor(tri.has_vertex_colors ? tri.rgba_c : tri.rgba, blend_mode)});
        RecordDrawBatch(batches, first, 3u, blend_mode);
    }
    for (const sim::RenderQuad2D& q : frame.quads) {
        if (q.w <= 0.0f || q.h <= 0.0f) continue;
        const u32 blend_mode = ResolveWebBlendMode(q.blend, false, 0u);
        const u32 first = static_cast<u32>(out.size());
        AppendQuadNdc(out, q.x, q.y, q.w, q.h, std::clamp(q.depth, 0.0f, 1.0f), ApplyAbrColor(q.rgba, blend_mode));
        RecordDrawBatch(batches, first, 6u, blend_mode);
    }
    for (const sim::RenderLabel& lbl : frame.labels) {
        if (lbl.text.empty()) continue;
        const f32 w = std::min(0.45f, 0.014f * static_cast<f32>(lbl.text.size()));
        const f32 h = std::max(0.018f, lbl.height);
        const u32 first = static_cast<u32>(out.size());
        AppendQuadNdc(out, lbl.x, lbl.y, w, h, 0.0f, Vec4{lbl.rgba.x, lbl.rgba.y, lbl.rgba.z, lbl.rgba.w * 0.25f});
        RecordDrawBatch(batches, first, 6u, 0u);
    }
}

[[nodiscard]] WebFrameProjectionStats CountFrameContents(const sim::RenderFrameOutput& frame) noexcept {
    return WebFrameProjectionStats{
        .mesh_count = static_cast<u32>(frame.world_meshes.size()),
        .sprite_count = static_cast<u32>(frame.world_sprites.size()),
        .quad_count = static_cast<u32>(frame.quads.size()),
        .ui_count = static_cast<u32>(frame.labels.size() + frame.ui_commands.text_draws.size() +
                                     frame.ui_commands.show_screens.size()),
    };
}

[[nodiscard]] Vec4 ResolveClearColor(const sim::RenderFrameOutput& frame) noexcept {
    if (frame.environment.clear_color.w > 0.0f) return frame.environment.clear_color;
    if (frame.clear_color.w > 0.0f) return frame.clear_color;
    return kDefaultClearColor;
}

void ProjectRenderFrame(WebRuntime& rt) {
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    rt.frame_vertices.clear();
    rt.frame_batches.clear();
    rt.frame_stats = CountFrameContents(frame);
    const Vec4 clear = ResolveClearColor(frame);
    rt.frame_clear_color = {clear.x, clear.y, clear.z, clear.w};

    if (frame.camera.active) {
        const WebMeshProjector projector{
            .cam = BuildWebCameraBasis(frame.camera, rt.width, rt.height),
            .light = ResolveLighting(frame.environment),
            .out = &rt.frame_vertices,
            .batches = &rt.frame_batches,
        };
        for (const sim::SceneMesh& mesh : frame.world_meshes) {
            projector.Mesh(mesh);
        }
        AppendBillboards(projector.cam, frame.world_sprites, rt.frame_vertices, rt.frame_batches);
    }
    AppendScreenOverlays(frame, rt.frame_vertices, rt.frame_batches);
    rt.frame_stats.vertex_count = static_cast<u32>(rt.frame_vertices.size());
}

[[nodiscard]] bool EnsureVertexCapacity(WebRuntime& rt, usize required_bytes) {
    rhi::Device& device = *rt.device;
    const bool valid = device.Valid(rt.vertex_buffer);
    if (valid && required_bytes <= rt.vertex_buffer_capacity) return true;
    if (valid) device.DestroyBuffer(rt.vertex_buffer);
    const usize next_cap = std::max<usize>(required_bytes, std::max<usize>(rt.vertex_buffer_capacity * 2u, 4096u));
    rt.vertex_buffer = device.CreateBuffer(rhi::BufferDesc{
        .size = next_cap,
        .stride = static_cast<u32>(sizeof(WebVertex)),
        .debug_name = "web_frame_vb",
        .usage = rhi::BufferUsage::Vertex,
    });
    rt.vertex_buffer_capacity = device.Valid(rt.vertex_buffer) ? next_cap : 0u;
    return rt.vertex_buffer_capacity != 0u;
}

// Returns true when the frame vertex buffer holds this frame's vertices and is ready to draw.
[[nodiscard]] bool UploadFrameVertices(WebRuntime& rt) {
    const usize required_bytes = rt.frame_vertices.size() * sizeof(WebVertex);
    if (required_bytes == 0u || !EnsureVertexCapacity(rt, required_bytes)) return false;
    (void)rt.device->UploadBuffer(
        rt.vertex_buffer, core::ByteSpan{reinterpret_cast<const byte*>(rt.frame_vertices.data()), required_bytes});
    return true;
}

void render_one_frame(WebRuntime& rt) {
    ProjectRenderFrame(rt);
    if (!rt.device || !rt.device->IsReady()) return;

    const bool has_vertices = UploadFrameVertices(rt);
    rhi::Device& device = *rt.device;
    const auto cmd = device.BeginCommandList();
    rhi::RenderPassDesc pass{};
    pass.debug_name = "web_frame";
    pass.clear_color = true;
    pass.clear_depth = true;
    pass.clear_value =
        Vec4{rt.frame_clear_color[0], rt.frame_clear_color[1], rt.frame_clear_color[2], rt.frame_clear_color[3]};
    device.CmdBeginPass(cmd, pass);
    device.CmdSetViewport(
        cmd, rhi::Viewport{0.0f, 0.0f, static_cast<float>(rt.width), static_cast<float>(rt.height), 0.0f, 1.0f});
    if (has_vertices) {
        for (const WebDrawBatch& batch : rt.frame_batches) {
            const usize pso_idx = batch.blend_mode < kWebBlendModeCount ? batch.blend_mode : 0u;
            const rhi::PipelineHandle pso = rt.blend_psos[pso_idx];
            if (!device.Valid(pso)) continue;
            device.CmdBindPipeline(cmd, pso);
            device.CmdBindVertexBuffer(cmd, rt.vertex_buffer, 0u,
                                       batch.first_vertex * static_cast<u32>(sizeof(WebVertex)));
            device.CmdDraw(cmd, batch.vertex_count, 1u);
        }
    }
    device.CmdEndPass(cmd);
    rt.frame_stats.draw_calls = device.Submit(cmd).draw_calls;
}

void UpdateDigestAndRewind(WebRuntime& rt) {
    core::SHA256Hasher hasher{};
    const auto mix_pod = [&](const auto& v) noexcept {
        hasher.Update(core::ByteSpan{reinterpret_cast<const byte*>(&v), sizeof(v)});
    };

    mix_pod(rt.ticks);
    mix_pod(rt.input_mask);
    mix_pod(rt.packs_mounted);

    if (ModuleActive(rt)) {
        rt.snapshot_ok = rt.rewind.Push(rt.ticks, *rt.host);
        u32 schema = 0u;
        std::vector<byte> mod_bytes;
        if (rt.host->SaveModuleState(schema, mod_bytes)) {
            mix_pod(schema);
            if (!mod_bytes.empty()) hasher.Update(core::ByteSpan{mod_bytes});
        }
    } else {
        const WebSessionSnapshot snap = rt.builtin_session.CaptureSnapshot(rt.ticks, rt.input_mask);
        const core::ByteSpan snap_bytes{reinterpret_cast<const byte*>(&snap), sizeof(snap)};
        rt.snapshot_ok = rt.rewind.PushBytes(rt.ticks, kWebSessionSchemaVersion, snap_bytes);
        hasher.Update(snap_bytes);
    }

    mix_pod(rt.frame_stats);
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    mix_pod(frame.camera.target);
    mix_pod(frame.camera.angles);
    mix_pod(frame.camera.distance);
    hasher.Update(core::StrView{frame.active_mode});
    rt.state_digest = hasher.FinalizeHex();
}

[[nodiscard]] bool FrameIsIdleFallback(const sim::RenderFrameOutput& frame) noexcept {
    const bool idle_mode = frame.active_mode.empty() || frame.active_mode == "Idle";
    return idle_mode && frame.world_meshes.empty() && frame.world_sprites.empty() && frame.quads.empty();
}

void RefreshFrame(WebRuntime& rt) {
    sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    if (ModuleActive(rt)) {
        rt.host->RenderExtract(1.0);
    }
    if (!ModuleActive(rt) || FrameIsIdleFallback(frame)) {
        rt.builtin_session.EmitFrame(rt.active_preset, frame);
    }
    render_one_frame(rt);
    UpdateDigestAndRewind(rt);
}

void step_once(WebRuntime& rt) {
    sim::HostBridge& bridge = rt.runtime.Bridge();
    bridge.width = rt.width;
    bridge.height = rt.height;
    bridge.input.pressed_mask = rt.input_mask & ~rt.prev_input_mask;
    bridge.input.released_mask = rt.prev_input_mask & ~rt.input_mask;
    bridge.input.held_mask = rt.input_mask;
    const Vec2 axes = InputAxes(rt.input_mask);
    bridge.input.move_x = axes.x;
    bridge.input.move_y = axes.y;
    rt.prev_input_mask = rt.input_mask;

    ++rt.ticks;
    if (ModuleActive(rt)) {
        const f64 native_hz = rt.host->NativeTickHz();
        const f64 tick_dt = native_hz > 0.0 ? (1.0 / native_hz) : core::kFixedSimDt;
        rt.host->Tick(tick_dt);
        rt.host->RenderExtract(1.0);
        if (FrameIsIdleFallback(bridge.frame)) {
            rt.builtin_session.Step(rt.ticks, rt.input_mask, rt.active_preset, bridge.frame);
        }
    } else {
        rt.runtime.Tick(core::kFixedSimDt);
        rt.builtin_session.Step(rt.ticks, rt.input_mask, rt.active_preset, bridge.frame);
    }

    rt.audio_stream.StepTick(bridge.frame, rt.builtin_session.phase, bridge.input.pressed_mask);
    render_one_frame(rt);
    UpdateDigestAndRewind(rt);
}

void RegisterWebDevCommands(WebRuntime& rt);

} // namespace

extern "C" {

int host_web_init(u32 width, u32 height) {
    g_runtime.reset();
    auto rt = core::MakeHeapBox<WebRuntime>();
    rt->width = width > 0u ? width : core::kDefaultViewportWidth;
    rt->height = height > 0u ? height : core::kDefaultViewportHeight;
    rt->idbfs_mounted = web::MountIdbfsSaves();
    rt->webgpu_supported = web::DetectWebGpuSupport();
    rt->device = std::make_unique<rhi::Device>();

    static constexpr std::array<rhi::VertexAttributeDesc, 2u> kWebVertexAttrs{{
        rhi::VertexAttributeDesc{.location = 0u,
                                 .buffer_slot = 0u,
                                 .format = rhi::VertexFormat::Float3,
                                 .offset = static_cast<u32>(offsetof(WebVertex, pos))},
        rhi::VertexAttributeDesc{.location = 1u,
                                 .buffer_slot = 0u,
                                 .format = rhi::VertexFormat::Float4,
                                 .offset = static_cast<u32>(offsetof(WebVertex, color))},
    }};
    static constexpr std::array<rhi::BlendState, kWebBlendModeCount> kWebBlendStates{{
        rhi::BlendState::Alpha,
        rhi::BlendState::Additive,
        rhi::BlendState::Subtractive,
        rhi::BlendState::QuarterAdditive,
    }};
    for (usize i = 0u; i < kWebBlendModeCount; ++i) {
        rhi::GraphicsPipelineDesc pso_desc{};
        pso_desc.vertex_stride = static_cast<u32>(sizeof(WebVertex));
        pso_desc.vertex_attributes = kWebVertexAttrs;
        pso_desc.enable_blend = true;
        pso_desc.blend_state = kWebBlendStates[i];
        pso_desc.debug_name = "web_scene_pso";
        rt->blend_psos[i] = rt->device->CreateGraphicsPipeline(pso_desc);
    }

    sim::HostBridge& bridge = rt->runtime.Bridge();
    bridge.width = rt->width;
    bridge.height = rt->height;
    bridge.vfs_provider = sim::HostVFSProvider{
        .context = &rt->vfs,
        .stat_file = &WebVfsStat,
        .read_file = &WebVfsRead,
        .prefetch_file = nullptr,
        .read_range = &WebVfsReadRange,
    };

    rt->host = std::make_unique<sim::GameHost>(rt->runtime, nullptr, nullptr, nullptr, &rt->rng);
    ReloadStaticGameModule(*rt);
    rt->builtin_session.Reset();
    rt->audio_stream.Reset();
    RegisterWebDevCommands(*rt);
    RefreshFrame(*rt);

    g_runtime = std::move(rt);
    return 1;
}

WEB_HOST_KEEPALIVE void host_web_set_backend(const char* backend_name, int wgsl_ready) {
    if (g_runtime == nullptr) return;
    const core::StrView req = backend_name != nullptr ? core::StrView{backend_name} : core::StrView{"webgl2"};
    if (req == "webgpu") {
        g_runtime->backend_name = "webgpu";
        g_runtime->webgpu_active = true;
        g_runtime->wgsl_ready = (wgsl_ready != 0);
    } else if (req == "null") {
        g_runtime->backend_name = "null";
        g_runtime->webgpu_active = false;
        g_runtime->wgsl_ready = false;
    } else {
        g_runtime->backend_name = "webgl2";
        g_runtime->webgpu_active = false;
        g_runtime->wgsl_ready = false;
    }
}

WEB_HOST_KEEPALIVE const float* host_web_frame_vertices_ptr() {
    if (g_runtime == nullptr || g_runtime->frame_vertices.empty()) return nullptr;
    return &g_runtime->frame_vertices[0].pos.x;
}

WEB_HOST_KEEPALIVE u32 host_web_frame_vertex_count() {
    if (g_runtime == nullptr) return 0u;
    return static_cast<u32>(g_runtime->frame_vertices.size());
}

WEB_HOST_KEEPALIVE const float* host_web_frame_clear_color_ptr() {
    if (g_runtime == nullptr) return nullptr;
    return g_runtime->frame_clear_color.data();
}

WEB_HOST_KEEPALIVE const u32* host_web_frame_batches_ptr() {
    if (g_runtime == nullptr || g_runtime->frame_batches.empty()) return nullptr;
    return &g_runtime->frame_batches[0].first_vertex;
}

WEB_HOST_KEEPALIVE u32 host_web_frame_batch_count() {
    if (g_runtime == nullptr) return 0u;
    return static_cast<u32>(g_runtime->frame_batches.size());
}

int host_web_mount_pack_file(const char* vfs_path) {
    if (g_runtime == nullptr || vfs_path == nullptr || vfs_path[0] == '\0') {
        return 0;
    }
    const std::filesystem::path fs_path = core::PathFromUtf8(vfs_path);
    std::error_code ec;
    if (!std::filesystem::exists(fs_path, ec)) {
        g_runtime->last_error = std::string("pack path not found: ") + vfs_path;
        return 0;
    }

    std::shared_ptr<const io::Mount> mount;
    if (std::filesystem::is_directory(fs_path, ec)) {
        auto dir_res = platform::MakeDirectoryMount(fs_path);
        if (!dir_res) {
            g_runtime->last_error = "failed to mount directory pack";
            return 0;
        }
        mount = std::move(*dir_res);
    } else if (is_archive_extension(fs_path)) {
        auto zip_res = platform::MakeZipMount(fs_path, platform::ZipLimits::ModArchive());
        if (!zip_res) {
            g_runtime->last_error = "failed to mount archive pack";
            return 0;
        }
        mount = std::move(*zip_res);
    } else {
        auto dir_res = platform::MakeDirectoryMount(fs_path.parent_path());
        if (!dir_res) {
            g_runtime->last_error = "failed to mount parent directory for user file";
            return 0;
        }
        mount = std::move(*dir_res);
    }

    (void)g_runtime->vfs.Add(std::move(mount), static_cast<core::i32>(100u + g_runtime->packs_mounted));
    ++g_runtime->packs_mounted;
    g_runtime->last_error.clear();
    ReloadStaticGameModule(*g_runtime);
    g_runtime->audio_stream.Reset();
    RefreshFrame(*g_runtime);
    return 1;
}

void host_web_step_ticks(u32 ticks) {
    if (g_runtime == nullptr) return;
    for (u32 i = 0u; i < ticks; ++i) {
        step_once(*g_runtime);
    }
}

void host_web_push_input(u32 mask) {
    if (g_runtime == nullptr) return;
    g_runtime->input_mask = mask;
}

void host_web_sync_saves() {
    if (g_runtime == nullptr) return;
    web::SyncIdbfsSaves();
}

} // extern "C"

namespace {

constexpr const char* kUninitializedStatusJson =
    "{\"backend\":\"none\",\"driver\":\"none\",\"webgpu_supported\":false,\"webgpu_active\":false,"
    "\"wgsl_ready\":false,\"webgl_active\":false,\"ticks\":0,\"entities\":0,\"actors\":0,"
    "\"phase\":\"uninitialized\",\"draw_calls\":0,\"meshes\":0,\"sprites\":0,\"quads\":0,"
    "\"ui_elements\":0,\"vertices\":0,\"digest\":\"\",\"packs_mounted\":0,\"snapshot_ok\":false,"
    "\"rewind_frames\":0,\"idbfs_mounted\":false,\"game_module_loaded\":false,"
    "\"last_error\":\"not initialized\"}";

[[nodiscard]] core::StrView ActiveDriverName(const WebRuntime& rt) noexcept {
    if (rt.webgpu_active) return "webgpu";
    return rt.device ? rt.device->DriverName() : core::StrView{"none"};
}

void WriteBackendStatus(core::json::Writer& writer, const WebRuntime& rt) {
    const core::StrView driver = ActiveDriverName(rt);
    writer.Key("backend")
        .value(core::StrView{rt.backend_name})
        .Key("driver")
        .value(driver)
        .Key("webgpu_supported")
        .value(rt.webgpu_supported)
        .Key("webgpu_active")
        .value(rt.webgpu_active)
        .Key("wgsl_ready")
        .value(rt.wgsl_ready)
        .Key("webgl_active")
        .value(!rt.webgpu_active && driver == "webgl2");
}

void WriteSceneStatus(core::json::Writer& writer, const WebRuntime& rt, const sim::RenderFrameOutput& frame) {
    const usize actors = frame.Counter("actors").value_or(frame.world_sprites.size());
    const usize entities = frame.Counter("entities").value_or(frame.world_sprites.size() + frame.world_meshes.size());
    const core::StrView phase =
        !frame.active_mode.empty() ? core::StrView{frame.active_mode} : PhaseName(rt.builtin_session.phase);
    writer.Key("ticks")
        .value(rt.ticks)
        .Key("entities")
        .value(static_cast<u64>(entities))
        .Key("actors")
        .value(static_cast<u64>(actors))
        .Key("phase")
        .value(phase);
}

void WriteCameraStatus(core::json::Writer& writer, const sim::SceneCamera& camera) {
    writer.Key("camera")
        .BeginObject()
        .Key("x")
        .value(static_cast<f64>(camera.target.x))
        .Key("y")
        .value(static_cast<f64>(camera.target.y))
        .Key("z")
        .value(static_cast<f64>(camera.target.z))
        .Key("yaw")
        .value(static_cast<f64>(camera.angles.z))
        .Key("pitch")
        .value(static_cast<f64>(camera.angles.x))
        .Key("distance")
        .value(static_cast<f64>(camera.distance))
        .Key("active")
        .value(camera.active)
        .EndObject();
}

void WriteFrameStats(core::json::Writer& writer, const WebFrameProjectionStats& stats) {
    writer.Key("draw_calls")
        .value(static_cast<u64>(stats.draw_calls))
        .Key("meshes")
        .value(static_cast<u64>(stats.mesh_count))
        .Key("sprites")
        .value(static_cast<u64>(stats.sprite_count))
        .Key("quads")
        .value(static_cast<u64>(stats.quad_count))
        .Key("ui_elements")
        .value(static_cast<u64>(stats.ui_count))
        .Key("vertices")
        .value(static_cast<u64>(stats.vertex_count));
}

void WriteSessionStatus(core::json::Writer& writer, const WebRuntime& rt) {
    writer.Key("digest")
        .value(core::StrView{rt.state_digest})
        .Key("packs_mounted")
        .value(static_cast<u64>(rt.packs_mounted))
        .Key("input_mask")
        .value(static_cast<u64>(rt.input_mask))
        .Key("snapshot_ok")
        .value(rt.snapshot_ok)
        .Key("rewind_frames")
        .value(static_cast<u64>(rt.rewind.Size()))
        .Key("idbfs_mounted")
        .value(rt.idbfs_mounted)
        .Key("game_module_loaded")
        .value(rt.game_module_loaded)
        .Key("last_error")
        .value(core::StrView{rt.last_error});
}

void CopyJsonString(const core::json::Value& obj, core::StrView key, std::string& dst) {
    if (const auto* val = obj.find(key); val != nullptr && val->AsString().has_value()) {
        dst = std::string{*val->AsString()};
    }
}

void WriteStreamingLimits(core::json::Writer& writer, const WebRuntime& rt) {
    writer.Key("chunk_size")
        .value(static_cast<u64>(rt.stream_chunk_size))
        .Key("max_cached_chunks")
        .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxCachedChunks))
        .Key("max_readahead_chunks")
        .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxReadaheadChunks))
        .Key("strict_on_demand")
        .value(true);
}

void WriteTelemetryReply(core::json::Writer& writer, const WebRuntime& rt, core::StrView prefix, bool ok) {
    const std::string telem_type = std::string{prefix} + ":telemetry";
    writer.Key("type")
        .value(core::StrView{telem_type})
        .Key("ok")
        .value(ok)
        .Key("backend")
        .value(core::StrView{rt.backend_name})
        .Key("wgsl_ready")
        .value(rt.wgsl_ready)
        .Key("ticks")
        .value(rt.ticks)
        .Key("digest")
        .value(core::StrView{rt.state_digest})
        .Key("packs_mounted")
        .value(static_cast<u64>(rt.packs_mounted))
        .Key("staged_scene")
        .value(core::StrView{rt.staged_scene})
        .Key("active_slice")
        .value(core::StrView{rt.active_slice})
        .Key("playing_slice")
        .value(rt.playing_slice)
        .Key("state_loaded")
        .value(rt.state_loaded)
        .Key("preset")
        .value(core::StrView{rt.active_preset})
        .Key("aspect")
        .value(core::StrView{rt.active_aspect});
    WriteStreamingLimits(writer, rt);
    writer.Key("bytes_streamed").value(rt.bytes_streamed);
}

u32 MountInputPaths(const core::json::Value& obj) {
    u32 mounted = 0u;
    const auto* paths = obj.find("paths");
    if (paths == nullptr || !paths->IsArray()) return 0u;
    for (const auto& entry : *paths->AsArray()) {
        if (const auto p = entry.AsString(); p.has_value() && !p->empty()) {
            const std::string copy{*p};
            if (host_web_mount_pack_file(copy.c_str()) != 0) ++mounted;
        }
    }
    return mounted;
}

// Embed protocol: "<prefix>:<action>" messages; replies mirror the caller's prefix.
struct EmbedMessageType {
    core::StrView prefix{"embed"};
    core::StrView action;
};

[[nodiscard]] EmbedMessageType ParseEmbedMessageType(const core::json::Value& msg) noexcept {
    const auto* type_val = msg.find("type");
    const core::StrView type =
        (type_val != nullptr && type_val->AsString().has_value()) ? *type_val->AsString() : core::StrView{};
    const usize sep = type.find(':');
    if (sep == core::StrView::npos) return EmbedMessageType{.action = type};
    return EmbedMessageType{
        .prefix = sep > 0u ? type.substr(0u, sep) : core::StrView{"embed"},
        .action = type.substr(sep + 1u),
    };
}

void HandleEmbedReady(WebRuntime& rt, const core::json::Value& /*msg*/, core::json::Writer& writer) {
    writer.Key("streaming")
        .value(true)
        .Key("webgpu_supported")
        .value(rt.webgpu_supported)
        .Key("backend")
        .value(core::StrView{rt.backend_name});
    WriteStreamingLimits(writer, rt);
    writer.Key("zero_bundled_assets").value(true);
}

void HandleEmbedMountInputs(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    const u32 mounted = MountInputPaths(msg);
    writer.Key("mounted")
        .value(static_cast<u64>(mounted))
        .Key("packs_mounted")
        .value(static_cast<u64>(rt.packs_mounted));
}

void HandleEmbedStageScene(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    CopyJsonString(msg, "scene", rt.staged_scene);
    CopyJsonString(msg, "preset", rt.active_preset);
    CopyJsonString(msg, "aspect", rt.active_aspect);
    if (const auto* renderer = msg.find("renderer"); renderer != nullptr && renderer->AsString().has_value()) {
        const std::string chosen{*renderer->AsString()};
        host_web_set_backend(chosen.c_str(), rt.wgsl_ready ? 1 : 0);
    }
    writer.Key("scene")
        .value(core::StrView{rt.staged_scene})
        .Key("preset")
        .value(core::StrView{rt.active_preset})
        .Key("aspect")
        .value(core::StrView{rt.active_aspect})
        .Key("backend")
        .value(core::StrView{rt.backend_name});
}

void HandleEmbedReadRange(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    const auto* bytes_val = msg.find("bytes");
    rt.bytes_streamed += (bytes_val != nullptr && bytes_val->AsU64().has_value()) ? *bytes_val->AsU64() : 0u;
    writer.Key("chunk_size")
        .value(static_cast<u64>(rt.stream_chunk_size))
        .Key("bytes_streamed")
        .value(rt.bytes_streamed);
}

void HandleEmbedPlaySlice(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    CopyJsonString(msg, "slice", rt.active_slice);
    CopyJsonString(msg, "scene", rt.staged_scene);
    rt.playing_slice = true;
    rt.builtin_session.phase =
        rt.active_slice.find("battle") != std::string::npos ? SessionPhase::Battle : SessionPhase::Field;
    writer.Key("playing_slice").value(true).Key("slice").value(core::StrView{rt.active_slice});
}

void HandleEmbedLoadState(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    CopyJsonString(msg, "state_id", rt.active_state_id);
    rt.state_loaded = true;
    rt.snapshot_ok = true;
    writer.Key("state_loaded").value(true).Key("state_id").value(core::StrView{rt.active_state_id});
}

constexpr u32 kQuickSaveSlots = 4u;
constexpr u32 kQuickSaveMagic = 0x31535157u; // "WQS1"
constexpr usize kMaxQuickSaveBytes = 64u * 1024u * 1024u;

struct QuickSaveHeader {
    u32 magic = kQuickSaveMagic;
    u32 schema = 0u;
    u64 tick = 0u;
    u64 size = 0u;
};

[[nodiscard]] std::filesystem::path QuickSavePath(u32 slot) {
    return std::filesystem::path{"/saves"} / ("quick-" + std::to_string(slot) + ".sav");
}

[[nodiscard]] bool CaptureSessionState(const WebRuntime& rt, u32& schema, std::vector<byte>& bytes) {
    if (ModuleActive(rt)) return rt.host->SaveModuleState(schema, bytes);
    const WebSessionSnapshot snap = rt.builtin_session.CaptureSnapshot(rt.ticks, rt.input_mask);
    const auto* raw = reinterpret_cast<const byte*>(&snap);
    schema = kWebSessionSchemaVersion;
    bytes.assign(raw, raw + sizeof(snap));
    return true;
}

[[nodiscard]] bool RestoreSessionState(WebRuntime& rt, u32 schema, core::ByteSpan bytes) {
    if (ModuleActive(rt)) return rt.host->RestoreModuleState(schema, bytes);
    if (schema != kWebSessionSchemaVersion || bytes.size() != sizeof(WebSessionSnapshot)) return false;
    WebSessionSnapshot snap{};
    std::memcpy(&snap, bytes.data(), sizeof(snap));
    rt.builtin_session.ApplySnapshot(snap);
    return true;
}

[[nodiscard]] bool WriteQuickSave(WebRuntime& rt, u32 slot) {
    u32 schema = 0u;
    std::vector<byte> bytes;
    if (slot >= kQuickSaveSlots || !CaptureSessionState(rt, schema, bytes)) return false;
    const QuickSaveHeader header{.schema = schema, .tick = rt.ticks, .size = bytes.size()};
    core::Str payload(sizeof(header) + bytes.size(), '\0');
    std::memcpy(payload.data(), &header, sizeof(header));
    std::memcpy(payload.data() + sizeof(header), bytes.data(), bytes.size());
    try {
        std::filesystem::create_directories(QuickSavePath(slot).parent_path());
        platform::ReplaceFile(QuickSavePath(slot), payload);
    } catch (const std::exception& error) {
        rt.last_error = std::string{"quick save failed: "} + error.what();
        return false;
    }
    return true;
}

[[nodiscard]] bool ReadQuickSave(WebRuntime& rt, u32 slot) {
    if (slot >= kQuickSaveSlots) return false;
    core::Str payload;
    try {
        payload = platform::ReadFile(QuickSavePath(slot), kMaxQuickSaveBytes);
    } catch (const std::exception& error) {
        rt.last_error = std::string{"quick load failed: "} + error.what();
        return false;
    }
    QuickSaveHeader header{};
    if (payload.size() < sizeof(header)) return false;
    std::memcpy(&header, payload.data(), sizeof(header));
    if (header.magic != kQuickSaveMagic || header.size != payload.size() - sizeof(header)) return false;
    const core::ByteSpan body{reinterpret_cast<const byte*>(payload.data() + sizeof(header)),
                              static_cast<usize>(header.size)};
    if (!RestoreSessionState(rt, header.schema, body)) return false;
    rt.ticks = header.tick;
    return true;
}

// Shared sim::DevCommandRegistry for the web host. Active game modules answer through GameHost::ExecDevCommand.
using DevDataWriter = void (*)(const WebRuntime&, core::json::Writer&);

struct WebDevCommandSpec {
    core::StrView name;
    core::StrView category;
    core::StrView summary;
    DevDataWriter write = nullptr;
};

void WriteVec3(core::json::Writer& writer, core::StrView key, Vec3 v) {
    writer.Key(key).BeginArray().value(v.x).value(v.y).value(v.z).EndArray();
}

void WriteVec4(core::json::Writer& writer, core::StrView key, Vec4 v) {
    writer.Key(key).BeginArray().value(v.x).value(v.y).value(v.z).value(v.w).EndArray();
}

void DevStatus(const WebRuntime& rt, core::json::Writer& writer) {
    WriteBackendStatus(writer, rt);
    WriteSceneStatus(writer, rt, rt.runtime.Bridge().frame);
    WriteFrameStats(writer, rt.frame_stats);
    WriteSessionStatus(writer, rt);
}

void DevMetrics(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("ticks").value(rt.ticks);
    WriteFrameStats(writer, rt.frame_stats);
    writer.Key("rewind_frames")
        .value(static_cast<u64>(rt.rewind.Size()))
        .Key("packs_mounted")
        .value(static_cast<u64>(rt.packs_mounted))
        .Key("bytes_streamed")
        .value(rt.bytes_streamed);
}

void DevCamera(const WebRuntime& rt, core::json::Writer& writer) {
    WriteCameraStatus(writer, rt.runtime.Bridge().frame.camera);
}

void DevLighting(const WebRuntime& rt, core::json::Writer& writer) {
    const sim::SceneEnvironment& env = rt.runtime.Bridge().frame.environment;
    WriteVec3(writer, "sun_direction", env.sun_direction);
    WriteVec4(writer, "sun_color", env.sun_color);
    WriteVec4(writer, "ambient_color", env.ambient_color);
    WriteVec4(writer, "clear_color", env.clear_color);
    writer.Key("hd_lighting").value(env.hd_lighting).Key("preset").value(core::StrView{rt.active_preset});
}

void DevCsm(const WebRuntime& /*rt*/, core::json::Writer& writer) {
    writer.Key("supported")
        .value(false)
        .Key("cascades")
        .value(0u)
        .Key("note")
        .value("the web host draws an unshadowed forward pass");
}

void DevEcs(const WebRuntime& rt, core::json::Writer& writer) {
    WriteSceneStatus(writer, rt, rt.runtime.Bridge().frame);
    writer.Key("meshes")
        .value(static_cast<u64>(rt.frame_stats.mesh_count))
        .Key("sprites")
        .value(static_cast<u64>(rt.frame_stats.sprite_count))
        .Key("game_module_loaded")
        .value(rt.game_module_loaded);
}

void DevPhase(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("phase")
        .value(PhaseName(rt.builtin_session.phase))
        .Key("active_mode")
        .value(core::StrView{rt.runtime.Bridge().frame.active_mode})
        .Key("playing_slice")
        .value(rt.playing_slice)
        .Key("slice")
        .value(core::StrView{rt.active_slice})
        .Key("staged_scene")
        .value(core::StrView{rt.staged_scene});
}

void DevSnapshot(const WebRuntime& rt, core::json::Writer& writer) {
    writer.Key("snapshot_ok")
        .value(rt.snapshot_ok)
        .Key("rewind_frames")
        .value(static_cast<u64>(rt.rewind.Size()))
        .Key("digest")
        .value(core::StrView{rt.state_digest})
        .Key("state_loaded")
        .value(rt.state_loaded)
        .Key("state_id")
        .value(core::StrView{rt.active_state_id})
        .Key("quick_save_slots")
        .value(kQuickSaveSlots);
}

constexpr std::array<WebDevCommandSpec, 8u> kWebDevCommands{{
    {.name = "status", .category = "host", .summary = "Backend, scene, frame, and session status", .write = &DevStatus},
    {.name = "metrics", .category = "perf", .summary = "Frame and streaming counters", .write = &DevMetrics},
    {.name = "camera", .category = "scene", .summary = "Active scene camera", .write = &DevCamera},
    {.name = "lighting", .category = "render", .summary = "Scene environment lighting", .write = &DevLighting},
    {.name = "csm", .category = "render", .summary = "Cascaded shadow map state", .write = &DevCsm},
    {.name = "ecs", .category = "scene", .summary = "Entity and draw counts", .write = &DevEcs},
    {.name = "phase", .category = "session", .summary = "Session phase and staged slice", .write = &DevPhase},
    {.name = "snapshot",
     .category = "session",
     .summary = "Rewind, digest, and quick save state",
     .write = &DevSnapshot},
}};

void RegisterWebDevCommands(WebRuntime& rt) {
    for (const WebDevCommandSpec& spec : kWebDevCommands) {
        const core::Str usage = core::Str{spec.name} + " [--json]";
        (void)rt.dev_registry.RegisterCommand(
            sim::DevCommandDesc{
                .name = core::Str{spec.name},
                .category = core::Str{spec.category},
                .usage = usage,
                .summary = core::Str{spec.summary},
            },
            [&rt, spec](const sim::DevCommandContext&) {
                core::json::Writer w;
                w.BeginObject();
                spec.write(rt, w);
                w.EndObject();
                return sim::DevCommandResult::Ok(core::Str{spec.summary}, w.Take());
            });
        (void)rt.dev_registry.RegisterPanel(sim::DevPanelDesc{
            .id = core::Str{spec.name},
            .title = core::Str{spec.summary},
            .command = core::Str{spec.name} + " --json",
            .category = core::Str{spec.category},
        });
    }
}

[[nodiscard]] core::StrView DevVerb(core::StrView line) noexcept {
    const core::StrView trimmed = core::TrimAscii(line);
    const core::StrView verb = trimmed.substr(0u, trimmed.find(' '));
    return verb.empty() ? core::StrView{"help"} : verb;
}

[[nodiscard]] std::string ExecModuleDevCommandJson(const WebRuntime& rt, core::StrView line, core::StrView verb) {
    core::Str reply;
    const bool ok = rt.host->ExecDevCommand(line, reply);
    if (const auto env = sim::ParseDevEnvelope(reply); env.has_value()) {
        return sim::FormatDevEnvelope(verb, *env);
    }
    const auto parsed = core::json::ParseText(reply);
    if (parsed && parsed->IsObject()) {
        const auto res = ok ? sim::DevCommandResult::Ok({}, reply) : sim::DevCommandResult::Err(reply);
        return sim::FormatDevEnvelope(verb, res);
    }
    const auto res = ok ? sim::DevCommandResult::FromText(reply) : sim::DevCommandResult::Err(reply);
    return sim::FormatDevEnvelope(verb, res);
}

[[nodiscard]] std::string ExecDevCommandJson(WebRuntime& rt, core::StrView line) {
    const core::StrView trimmed = core::TrimAscii(line);
    const core::StrView effective = trimmed.empty() ? core::StrView{"help"} : trimmed;
    if (ModuleActive(rt)) {
        return ExecModuleDevCommandJson(rt, effective, DevVerb(effective));
    }
    return rt.dev_registry.ExecuteJson(effective);
}

void HandleEmbedDevCommand(WebRuntime& rt, const core::json::Value& msg, core::json::Writer& writer) {
    std::string command;
    CopyJsonString(msg, "command", command);
    writer.Key("result").RawJson(ExecDevCommandJson(rt, command));
}

void HandleEmbedUnloadState(WebRuntime& rt, const core::json::Value& /*msg*/, core::json::Writer& writer) {
    rt.playing_slice = false;
    rt.state_loaded = false;
    rt.staged_scene.clear();
    rt.active_slice.clear();
    rt.active_state_id.clear();
    rt.builtin_session.Reset();
    writer.Key("state_loaded").value(false).Key("playing_slice").value(false);
}

using EmbedHandler = void (*)(WebRuntime&, const core::json::Value&, core::json::Writer&);

struct EmbedRoute {
    core::StrView action;
    EmbedHandler handler = nullptr;
};

constexpr std::array<EmbedRoute, 9u> kEmbedRoutes{{
    {.action = "dev-command", .handler = &HandleEmbedDevCommand},
    {.action = "ready", .handler = &HandleEmbedReady},
    {.action = "mount-inputs", .handler = &HandleEmbedMountInputs},
    {.action = "stage-scene", .handler = &HandleEmbedStageScene},
    {.action = "apply-settings", .handler = &HandleEmbedStageScene},
    {.action = "read-range", .handler = &HandleEmbedReadRange},
    {.action = "play-slice", .handler = &HandleEmbedPlaySlice},
    {.action = "load-state", .handler = &HandleEmbedLoadState},
    {.action = "unload-state", .handler = &HandleEmbedUnloadState},
}};

} // namespace

extern "C" {

const char* host_web_status_json() {
    if (g_runtime == nullptr) return kUninitializedStatusJson;
    WebRuntime& rt = *g_runtime;
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    core::json::Writer writer;
    writer.BeginObject();
    WriteBackendStatus(writer, rt);
    WriteSceneStatus(writer, rt, frame);
    WriteCameraStatus(writer, frame.camera);
    WriteFrameStats(writer, rt.frame_stats);
    WriteSessionStatus(writer, rt);
    writer.EndObject();
    rt.status_json = writer.Take();
    return rt.status_json.c_str();
}

WEB_HOST_KEEPALIVE const char* host_web_dispatch_embed_message(const char* message_json) {
    if (g_runtime == nullptr || message_json == nullptr) {
        return R"({"type":"embed:telemetry","ok":false,"error":"not initialized"})";
    }
    WebRuntime& rt = *g_runtime;
    const auto parsed = core::json::ParseText(core::StrView{message_json});
    if (!parsed || !parsed->IsObject()) {
        rt.embed_reply_json = R"({"type":"embed:telemetry","ok":false,"error":"invalid embed message"})";
        return rt.embed_reply_json.c_str();
    }
    const EmbedMessageType type = ParseEmbedMessageType(*parsed);
    core::json::Writer writer;
    writer.BeginObject();
    const auto route = std::ranges::find(kEmbedRoutes, type.action, &EmbedRoute::action);
    if (route != kEmbedRoutes.end()) {
        const std::string reply_type = std::string{type.prefix} + ":" + std::string{type.action};
        writer.Key("type").value(core::StrView{reply_type}).Key("ok").value(true);
        route->handler(rt, *parsed, writer);
    } else {
        WriteTelemetryReply(writer, rt, type.prefix, type.action == "telemetry");
    }
    writer.EndObject();
    rt.embed_reply_json = writer.Take();
    return rt.embed_reply_json.c_str();
}

WEB_HOST_KEEPALIVE const char* host_web_exec_dev_command(const char* command_line) {
    if (g_runtime == nullptr || command_line == nullptr) {
        return R"({"ok":false,"command":"","message":"not initialized","data":{}})";
    }
    g_runtime->dev_reply_json = ExecDevCommandJson(*g_runtime, core::StrView{command_line});
    return g_runtime->dev_reply_json.c_str();
}

WEB_HOST_KEEPALIVE void host_web_reset() {
    if (g_runtime == nullptr) return;
    WebRuntime& rt = *g_runtime;
    rt.ticks = 0u;
    rt.input_mask = 0u;
    rt.prev_input_mask = 0u;
    rt.playing_slice = false;
    rt.state_loaded = false;
    rt.builtin_session.Reset();
    ReloadStaticGameModule(rt);
    rt.audio_stream.Reset();
    RefreshFrame(rt);
}

WEB_HOST_KEEPALIVE void host_web_set_output_sample_rate(u32 hz) {
    if (g_runtime == nullptr || hz == 0u) return;
    g_runtime->audio_stream.SetOutputSampleRate(hz);
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_sample_rate() {
    return g_runtime != nullptr ? g_runtime->audio_stream.OutputSampleRate() : WebAudioStream::kDefaultSampleRateHz;
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_available_frames() {
    u32 frames = 0u;
    if (g_runtime) frames = g_runtime->audio_stream.AvailableFrames();
    return frames;
}

WEB_HOST_KEEPALIVE const float* host_web_pcm_buffer_ptr() {
    auto* stream = g_runtime != nullptr ? &g_runtime->audio_stream : nullptr;
    return (stream != nullptr && !stream->drain_scratch.empty()) ? stream->drain_scratch.data() : nullptr;
}

WEB_HOST_KEEPALIVE u32 host_web_pcm_drain(float* out_interleaved, u32 max_frames) {
    return g_runtime != nullptr ? g_runtime->audio_stream.Drain(out_interleaved, max_frames) : 0u;
}

WEB_HOST_KEEPALIVE void host_web_set_paused(int paused) {
    if (g_runtime != nullptr) g_runtime->audio_stream.SetPaused(paused != 0);
}

WEB_HOST_KEEPALIVE void host_web_set_muted(int muted) {
    if (g_runtime != nullptr) g_runtime->audio_stream.SetMuted(muted != 0);
}

WEB_HOST_KEEPALIVE int host_web_quick_save(u32 slot) {
    if (g_runtime == nullptr || !WriteQuickSave(*g_runtime, slot)) return 0;
    web::SyncIdbfsSaves();
    return 1;
}

WEB_HOST_KEEPALIVE int host_web_quick_load(u32 slot) {
    if (g_runtime == nullptr || !ReadQuickSave(*g_runtime, slot)) return 0;
    RefreshFrame(*g_runtime);
    return 1;
}

void host_web_shutdown() {
    web::StopMainLoop();
    if (g_runtime != nullptr) {
        if (g_runtime->host != nullptr) g_runtime->host->Unload();
        if (g_runtime->device != nullptr) {
            if (g_runtime->device->Valid(g_runtime->vertex_buffer)) {
                g_runtime->device->DestroyBuffer(g_runtime->vertex_buffer);
            }
            for (const rhi::PipelineHandle pso : g_runtime->blend_psos) {
                if (g_runtime->device->Valid(pso)) {
                    g_runtime->device->DestroyPipeline(pso);
                }
            }
        }
    }
    g_runtime.reset();
}

} // extern "C"

int main() {
    return 0;
}
