#include <engine/core/constants.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/chunked_source.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>
#include <engine/rhi/rhi.hpp>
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
#include <memory>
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

        if ((pressed & sim::HostInputMenu) != 0u) {
            phase = (phase == SessionPhase::Menu) ? SessionPhase::Field : SessionPhase::Menu;
        } else if ((pressed & sim::HostInputConfirm) != 0u) {
            if (phase == SessionPhase::Title) {
                phase = SessionPhase::Field;
            } else if (phase == SessionPhase::Field) {
                phase = SessionPhase::Battle;
            } else if (phase == SessionPhase::Battle) {
                phase = SessionPhase::Field;
            }
        } else if ((pressed & sim::HostInputCancel) != 0u && phase == SessionPhase::Menu) {
            phase = SessionPhase::Field;
        }

        const f32 move_x = ((input_mask & sim::HostInputRight) != 0u ? 1.0f : 0.0f) -
                           ((input_mask & sim::HostInputLeft) != 0u ? 1.0f : 0.0f);
        const f32 move_z = ((input_mask & sim::HostInputDown) != 0u ? 1.0f : 0.0f) -
                           ((input_mask & sim::HostInputUp) != 0u ? 1.0f : 0.0f);
        const f32 dt = static_cast<f32>(core::kFixedSimDt);

        if (phase == SessionPhase::Field || phase == SessionPhase::Battle) {
            WebActor& hero = actors[0];
            const f32 speed = 4.2f;
            hero.position.x = std::clamp(hero.position.x + move_x * speed * dt, -7.0f, 7.0f);
            hero.position.z = std::clamp(hero.position.z + move_z * speed * dt, -7.0f, 7.0f);
            if (std::abs(move_x) > 0.01f || std::abs(move_z) > 0.01f) {
                hero.heading = std::atan2(move_x, move_z);
            }
            if (actors.size() > 1u) {
                const Vec3 follow_target{hero.position.x - 1.6f, 0.0f, hero.position.z - 1.2f};
                actors[1].position.x += (follow_target.x - actors[1].position.x) * std::min(1.0f, 2.5f * dt);
                actors[1].position.z += (follow_target.z - actors[1].position.z) * std::min(1.0f, 2.5f * dt);
            }
            if (actors.size() > 3u) {
                const f32 patrol_angle = static_cast<f32>(tick) * 0.015f;
                actors[3].position.x = 2.8f + 1.1f * std::cos(patrol_angle);
                actors[3].position.z = 1.6f + 0.9f * std::sin(patrol_angle);
            }
        }

        const Vec3 desired_target{actors[0].position.x, 0.5f, actors[0].position.z};
        camera_target.x += (desired_target.x - camera_target.x) * 0.14f;
        camera_target.y += (desired_target.y - camera_target.y) * 0.14f;
        camera_target.z += (desired_target.z - camera_target.z) * 0.14f;
        camera_angles.z = (phase == SessionPhase::Battle) ? 0.62f : 0.35f;
        camera_distance = (phase == SessionPhase::Battle) ? 10.5f : 12.5f;

        EmitFrame(active_preset, frame);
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

[[nodiscard]] Vec3 NormalizeSafe(Vec3 v, Vec3 fallback) noexcept {
    const f32 len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    if (len2 <= 1e-10f) return fallback;
    const f32 inv = 1.0f / std::sqrt(len2);
    return {v.x * inv, v.y * inv, v.z * inv};
}

[[nodiscard]] Vec3 Cross(Vec3 a, Vec3 b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] f32 Dot(Vec3 a, Vec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] WebCameraBasis BuildWebCameraBasis(const sim::SceneCamera& cam, u32 width, u32 height) noexcept {
    WebCameraBasis out{};
    const f32 pitch = cam.angles.x;
    const f32 yaw = cam.angles.z;
    const f32 cp = std::cos(pitch);
    const f32 sp = std::sin(pitch);
    const f32 cy = std::cos(yaw);
    const f32 sy = std::sin(yaw);

    const Vec3 forward = NormalizeSafe({-sy * cp, sp, -cy * cp}, {0.0f, -0.4f, -0.9165f});
    const Vec3 right = NormalizeSafe(Cross(forward, {0.0f, 1.0f, 0.0f}), {1.0f, 0.0f, 0.0f});
    const Vec3 up = NormalizeSafe(Cross(right, forward), {0.0f, 1.0f, 0.0f});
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

struct WebFrameProjectionStats {
    u32 draw_calls = 0u;
    u32 mesh_count = 0u;
    u32 sprite_count = 0u;
    u32 quad_count = 0u;
    u32 ui_count = 0u;
    u32 vertex_count = 0u;
};

struct WebRuntime {
    std::unique_ptr<rhi::Device> device;
    rhi::PipelineHandle scene_pso{};
    rhi::BufferHandle vertex_buffer{};
    usize vertex_buffer_capacity = 0u;
    io::Vfs vfs;
    core::RNGHub rng{};
    sim::SimRuntime runtime;
    std::unique_ptr<sim::GameHost> host;
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = kWebRewindCapacity}};
    WebSceneSession builtin_session{};
    std::vector<WebVertex> frame_vertices;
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
};

core::memory::HeapBox<WebRuntime> g_runtime;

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

void ProjectRenderFrame(WebRuntime& rt) {
    const sim::RenderFrameOutput& frame = rt.runtime.Bridge().frame;
    rt.frame_vertices.clear();
    rt.frame_stats = {};
    rt.frame_stats.mesh_count = static_cast<u32>(frame.world_meshes.size());
    rt.frame_stats.sprite_count = static_cast<u32>(frame.world_sprites.size());
    rt.frame_stats.quad_count = static_cast<u32>(frame.quads.size());
    rt.frame_stats.ui_count = static_cast<u32>(frame.labels.size() + frame.ui_commands.text_draws.size() +
                                               frame.ui_commands.show_screens.size());

    const Vec4 clear = (frame.environment.clear_color.w > 0.0f)
                           ? frame.environment.clear_color
                           : ((frame.clear_color.w > 0.0f) ? frame.clear_color : Vec4{0.06f, 0.09f, 0.13f, 1.0f});
    rt.frame_clear_color = {clear.x, clear.y, clear.z, clear.w};

    const Vec3 sun_dir = NormalizeSafe(frame.environment.sun_direction, {0.42f, 0.82f, 0.39f});
    const Vec3 ambient{frame.environment.ambient_color.x, frame.environment.ambient_color.y,
                       frame.environment.ambient_color.z};

    if (frame.camera.active) {
        const WebCameraBasis cam = BuildWebCameraBasis(frame.camera, rt.width, rt.height);

        const auto shade_vertex = [&](const sim::SceneVertex& v) -> Vec4 {
            const Vec3 n = NormalizeSafe(v.normal, {0.0f, 1.0f, 0.0f});
            const f32 ndl = std::max(0.0f, Dot(n, sun_dir));
            const f32 light_r = std::min(1.35f, ambient.x + frame.environment.sun_color.x * ndl * 0.72f);
            const f32 light_g = std::min(1.35f, ambient.y + frame.environment.sun_color.y * ndl * 0.72f);
            const f32 light_b = std::min(1.35f, ambient.z + frame.environment.sun_color.z * ndl * 0.72f);
            return Vec4{std::min(1.0f, v.color.x * light_r), std::min(1.0f, v.color.y * light_g),
                        std::min(1.0f, v.color.z * light_b), v.color.w};
        };

        for (const sim::SceneMesh& mesh : frame.world_meshes) {
            const auto emit_tri = [&](const sim::SceneVertex& a, const sim::SceneVertex& b, const sim::SceneVertex& c) {
                Vec3 pa{};
                Vec3 pb{};
                Vec3 pc{};
                if (!ProjectWorldPoint(cam, a.position, pa) || !ProjectWorldPoint(cam, b.position, pb) ||
                    !ProjectWorldPoint(cam, c.position, pc)) {
                    return;
                }
                rt.frame_vertices.push_back(WebVertex{pa, shade_vertex(a)});
                rt.frame_vertices.push_back(WebVertex{pb, shade_vertex(b)});
                rt.frame_vertices.push_back(WebVertex{pc, shade_vertex(c)});
            };
            if (!mesh.indices.empty()) {
                for (usize i = 0u; i + 2u < mesh.indices.size(); i += 3u) {
                    const u32 i0 = mesh.indices[i];
                    const u32 i1 = mesh.indices[i + 1u];
                    const u32 i2 = mesh.indices[i + 2u];
                    if (i0 < mesh.vertices.size() && i1 < mesh.vertices.size() && i2 < mesh.vertices.size()) {
                        emit_tri(mesh.vertices[i0], mesh.vertices[i1], mesh.vertices[i2]);
                    }
                }
            } else {
                for (usize i = 0u; i + 2u < mesh.vertices.size(); i += 3u) {
                    emit_tri(mesh.vertices[i], mesh.vertices[i + 1u], mesh.vertices[i + 2u]);
                }
            }
        }

        // Back-to-front sorted 3D actor billboards.
        struct ProjectedBillboard {
            f32 depth = 0.0f;
            Vec3 tl{};
            Vec3 tr{};
            Vec3 br{};
            Vec3 bl{};
            Vec4 color{};
        };
        std::vector<ProjectedBillboard> billboards;
        billboards.reserve(frame.world_sprites.size());
        for (const sim::SceneSprite& sp : frame.world_sprites) {
            if (!sp.world_space) continue;
            const f32 half_w = sp.size.x * 0.5f;
            const f32 y0 = -sp.pivot.y * sp.size.y + sp.size.y;
            const f32 y1 = y0 - sp.size.y;
            const Vec3 p_tl{sp.position.x - cam.right.x * half_w, sp.position.y + y0,
                            sp.position.z - cam.right.z * half_w};
            const Vec3 p_tr{sp.position.x + cam.right.x * half_w, sp.position.y + y0,
                            sp.position.z + cam.right.z * half_w};
            const Vec3 p_br{sp.position.x + cam.right.x * half_w, sp.position.y + y1,
                            sp.position.z + cam.right.z * half_w};
            const Vec3 p_bl{sp.position.x - cam.right.x * half_w, sp.position.y + y1,
                            sp.position.z - cam.right.z * half_w};
            Vec3 ndc_tl{};
            Vec3 ndc_tr{};
            Vec3 ndc_br{};
            Vec3 ndc_bl{};
            if (!ProjectWorldPoint(cam, p_tl, ndc_tl) || !ProjectWorldPoint(cam, p_tr, ndc_tr) ||
                !ProjectWorldPoint(cam, p_br, ndc_br) || !ProjectWorldPoint(cam, p_bl, ndc_bl)) {
                continue;
            }
            const f32 avg_z = 0.25f * (ndc_tl.z + ndc_tr.z + ndc_br.z + ndc_bl.z);
            billboards.push_back(ProjectedBillboard{avg_z, ndc_tl, ndc_tr, ndc_br, ndc_bl, sp.color});
        }
        std::ranges::sort(billboards,
                          [](const ProjectedBillboard& a, const ProjectedBillboard& b) { return a.depth > b.depth; });
        for (const ProjectedBillboard& bb : billboards) {
            rt.frame_vertices.push_back(WebVertex{bb.tl, bb.color});
            rt.frame_vertices.push_back(WebVertex{bb.tr, bb.color});
            rt.frame_vertices.push_back(WebVertex{bb.br, bb.color});
            rt.frame_vertices.push_back(WebVertex{bb.tl, bb.color});
            rt.frame_vertices.push_back(WebVertex{bb.br, bb.color});
            rt.frame_vertices.push_back(WebVertex{bb.bl, bb.color});
        }
    }

    for (const sim::RenderTriangle& tri : frame.triangles) {
        const auto to_ndc = [](Vec2 p, f32 z) noexcept -> Vec3 {
            return {p.x * 2.0f - 1.0f, 1.0f - p.y * 2.0f, std::clamp(z, 0.0f, 1.0f)};
        };
        const Vec4 cb = tri.has_vertex_colors ? tri.rgba_b : tri.rgba;
        const Vec4 cc = tri.has_vertex_colors ? tri.rgba_c : tri.rgba;
        rt.frame_vertices.push_back(WebVertex{to_ndc(tri.a, tri.z_a), tri.rgba});
        rt.frame_vertices.push_back(WebVertex{to_ndc(tri.b, tri.z_b), cb});
        rt.frame_vertices.push_back(WebVertex{to_ndc(tri.c, tri.z_c), cc});
    }

    for (const sim::RenderQuad2D& q : frame.quads) {
        if (q.w <= 0.0f || q.h <= 0.0f) continue;
        AppendQuadNdc(rt.frame_vertices, q.x, q.y, q.w, q.h, std::clamp(q.depth, 0.0f, 1.0f), q.rgba);
    }

    for (const sim::RenderLabel& lbl : frame.labels) {
        if (lbl.text.empty()) continue;
        const f32 w = std::min(0.45f, 0.014f * static_cast<f32>(lbl.text.size()));
        const f32 h = std::max(0.018f, lbl.height);
        AppendQuadNdc(rt.frame_vertices, lbl.x, lbl.y, w, h, 0.0f,
                      Vec4{lbl.rgba.x, lbl.rgba.y, lbl.rgba.z, lbl.rgba.w * 0.25f});
    }

    rt.frame_stats.vertex_count = static_cast<u32>(rt.frame_vertices.size());
}

void render_one_frame(WebRuntime& rt) {
    ProjectRenderFrame(rt);
    if (!rt.device || !rt.device->IsReady()) return;

    const usize required_bytes = rt.frame_vertices.size() * sizeof(WebVertex);
    if (required_bytes > 0u) {
        if (!rt.device->Valid(rt.vertex_buffer) || required_bytes > rt.vertex_buffer_capacity) {
            if (rt.device->Valid(rt.vertex_buffer)) {
                rt.device->DestroyBuffer(rt.vertex_buffer);
                rt.vertex_buffer = {};
            }
            const usize next_cap =
                std::max<usize>(required_bytes, std::max<usize>(rt.vertex_buffer_capacity * 2u, 4096u));
            rt.vertex_buffer = rt.device->CreateBuffer(rhi::BufferDesc{
                .size = next_cap,
                .stride = static_cast<u32>(sizeof(WebVertex)),
                .debug_name = "web_frame_vb",
                .usage = rhi::BufferUsage::Vertex,
            });
            rt.vertex_buffer_capacity = rt.device->Valid(rt.vertex_buffer) ? next_cap : 0u;
        }
        if (rt.device->Valid(rt.vertex_buffer)) {
            (void)rt.device->UploadBuffer(
                rt.vertex_buffer,
                core::ByteSpan{reinterpret_cast<const byte*>(rt.frame_vertices.data()), required_bytes});
        }
    }

    const auto cmd = rt.device->BeginCommandList();
    rhi::RenderPassDesc pass{};
    pass.debug_name = "web_frame";
    pass.clear_color = true;
    pass.clear_depth = true;
    pass.clear_value =
        Vec4{rt.frame_clear_color[0], rt.frame_clear_color[1], rt.frame_clear_color[2], rt.frame_clear_color[3]};
    rt.device->CmdBeginPass(cmd, pass);
    rt.device->CmdSetViewport(
        cmd, rhi::Viewport{0.0f, 0.0f, static_cast<float>(rt.width), static_cast<float>(rt.height), 0.0f, 1.0f});
    if (rt.device->Valid(rt.scene_pso)) {
        rt.device->CmdBindPipeline(cmd, rt.scene_pso);
        if (rt.device->Valid(rt.vertex_buffer) && !rt.frame_vertices.empty()) {
            rt.device->CmdBindVertexBuffer(cmd, rt.vertex_buffer, 0u, 0u);
            rt.device->CmdDraw(cmd, static_cast<u32>(rt.frame_vertices.size()), 1u);
        }
    }
    rt.device->CmdEndPass(cmd);
    const rhi::FrameStats stats = rt.device->Submit(cmd);
    rt.frame_stats.draw_calls = stats.draw_calls;
}

void UpdateDigestAndRewind(WebRuntime& rt) {
    core::SHA256Hasher hasher{};
    const auto mix_pod = [&](const auto& v) noexcept {
        hasher.Update(core::ByteSpan{reinterpret_cast<const byte*>(&v), sizeof(v)});
    };

    mix_pod(rt.ticks);
    mix_pod(rt.input_mask);
    mix_pod(rt.packs_mounted);

    if (rt.game_module_loaded && rt.host && rt.host->IsLoaded()) {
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

void step_once(WebRuntime& rt) {
    sim::HostBridge& bridge = rt.runtime.Bridge();
    bridge.width = rt.width;
    bridge.height = rt.height;
    bridge.input.pressed_mask = rt.input_mask & ~rt.prev_input_mask;
    bridge.input.released_mask = rt.prev_input_mask & ~rt.input_mask;
    bridge.input.held_mask = rt.input_mask;
    bridge.input.move_x = ((rt.input_mask & sim::HostInputRight) != 0u ? 1.0f : 0.0f) -
                          ((rt.input_mask & sim::HostInputLeft) != 0u ? 1.0f : 0.0f);
    bridge.input.move_y = ((rt.input_mask & sim::HostInputDown) != 0u ? 1.0f : 0.0f) -
                          ((rt.input_mask & sim::HostInputUp) != 0u ? 1.0f : 0.0f);
    rt.prev_input_mask = rt.input_mask;

    ++rt.ticks;
    if (rt.game_module_loaded && rt.host && rt.host->IsLoaded()) {
        rt.host->Tick(core::kFixedSimDt);
        rt.host->RenderExtract(1.0);
    } else {
        rt.runtime.Tick(core::kFixedSimDt);
        rt.builtin_session.Step(rt.ticks, rt.input_mask, rt.active_preset, bridge.frame);
    }

    render_one_frame(rt);
    UpdateDigestAndRewind(rt);
}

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
    rhi::GraphicsPipelineDesc pso_desc{};
    pso_desc.vertex_stride = static_cast<u32>(sizeof(WebVertex));
    pso_desc.vertex_attributes = kWebVertexAttrs;
    pso_desc.enable_blend = true;
    pso_desc.blend_state = rhi::BlendState::Alpha;
    pso_desc.debug_name = "web_scene_pso";
    rt->scene_pso = rt->device->CreateGraphicsPipeline(pso_desc);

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
#if defined(ENGINE_WEB_HAS_STATIC_GAME_MODULE)
    rt->game_module_loaded = rt->host->LoadStatic(&engine_game_module_get_api);
    if (!rt->game_module_loaded) {
        rt->last_error = "static game module failed to initialize; running built-in web scene";
    }
#endif
    rt->builtin_session.Reset();
    if (!rt->game_module_loaded) {
        rt->builtin_session.EmitFrame(rt->active_preset, bridge.frame);
    }
    render_one_frame(*rt);
    UpdateDigestAndRewind(*rt);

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

const char* host_web_status_json() {
    if (g_runtime == nullptr) {
        return "{\"backend\":\"none\",\"driver\":\"none\",\"webgpu_supported\":false,\"webgpu_active\":false,"
               "\"wgsl_ready\":false,\"webgl_active\":false,\"ticks\":0,\"entities\":0,\"actors\":0,"
               "\"phase\":\"uninitialized\",\"draw_calls\":0,\"meshes\":0,\"sprites\":0,\"quads\":0,"
               "\"ui_elements\":0,\"vertices\":0,\"digest\":\"\",\"packs_mounted\":0,\"snapshot_ok\":false,"
               "\"rewind_frames\":0,\"idbfs_mounted\":false,\"game_module_loaded\":false,"
               "\"last_error\":\"not initialized\"}";
    }

    const sim::RenderFrameOutput& frame = g_runtime->runtime.Bridge().frame;
    const usize actor_count = frame.Counter("actors").value_or(frame.world_sprites.size());
    const usize entity_count =
        frame.Counter("entities").value_or(frame.world_sprites.size() + frame.world_meshes.size());
    const core::StrView phase_str =
        !frame.active_mode.empty() ? core::StrView{frame.active_mode} : PhaseName(g_runtime->builtin_session.phase);
    const core::StrView drv = g_runtime->webgpu_active
                                  ? core::StrView{"webgpu"}
                                  : (g_runtime->device ? g_runtime->device->DriverName() : core::StrView{"none"});
    const bool gl_active = !g_runtime->webgpu_active && drv == "webgl2";

    core::json::Writer writer;
    writer.BeginObject()
        .Key("backend")
        .value(core::StrView{g_runtime->backend_name})
        .Key("driver")
        .value(drv)
        .Key("webgpu_supported")
        .value(g_runtime->webgpu_supported)
        .Key("webgpu_active")
        .value(g_runtime->webgpu_active)
        .Key("wgsl_ready")
        .value(g_runtime->wgsl_ready)
        .Key("webgl_active")
        .value(gl_active)
        .Key("ticks")
        .value(g_runtime->ticks)
        .Key("entities")
        .value(static_cast<u64>(entity_count))
        .Key("actors")
        .value(static_cast<u64>(actor_count))
        .Key("phase")
        .value(phase_str)
        .Key("camera")
        .BeginObject()
        .Key("x")
        .value(static_cast<f64>(frame.camera.target.x))
        .Key("y")
        .value(static_cast<f64>(frame.camera.target.y))
        .Key("z")
        .value(static_cast<f64>(frame.camera.target.z))
        .Key("yaw")
        .value(static_cast<f64>(frame.camera.angles.z))
        .Key("pitch")
        .value(static_cast<f64>(frame.camera.angles.x))
        .Key("distance")
        .value(static_cast<f64>(frame.camera.distance))
        .Key("active")
        .value(frame.camera.active)
        .EndObject()
        .Key("draw_calls")
        .value(static_cast<u64>(g_runtime->frame_stats.draw_calls))
        .Key("meshes")
        .value(static_cast<u64>(g_runtime->frame_stats.mesh_count))
        .Key("sprites")
        .value(static_cast<u64>(g_runtime->frame_stats.sprite_count))
        .Key("quads")
        .value(static_cast<u64>(g_runtime->frame_stats.quad_count))
        .Key("ui_elements")
        .value(static_cast<u64>(g_runtime->frame_stats.ui_count))
        .Key("vertices")
        .value(static_cast<u64>(g_runtime->frame_stats.vertex_count))
        .Key("digest")
        .value(core::StrView{g_runtime->state_digest})
        .Key("packs_mounted")
        .value(static_cast<u64>(g_runtime->packs_mounted))
        .Key("input_mask")
        .value(static_cast<u64>(g_runtime->input_mask))
        .Key("snapshot_ok")
        .value(g_runtime->snapshot_ok)
        .Key("rewind_frames")
        .value(static_cast<u64>(g_runtime->rewind.Size()))
        .Key("idbfs_mounted")
        .value(g_runtime->idbfs_mounted)
        .Key("game_module_loaded")
        .value(g_runtime->game_module_loaded)
        .Key("last_error")
        .value(core::StrView{g_runtime->last_error})
        .EndObject();
    g_runtime->status_json = writer.Take();
    return g_runtime->status_json.c_str();
}

namespace {

void CopyJsonString(const core::json::Value& obj, core::StrView key, std::string& dst) {
    if (const auto* val = obj.find(key); val != nullptr && val->AsString().has_value()) {
        dst = std::string{*val->AsString()};
    }
}

void WriteTelemetryReply(core::json::Writer& writer, core::StrView prefix, bool ok) {
    const std::string telem_type = std::string{prefix} + ":telemetry";
    writer.Key("type")
        .value(core::StrView{telem_type})
        .Key("ok")
        .value(ok)
        .Key("backend")
        .value(core::StrView{g_runtime->backend_name})
        .Key("wgsl_ready")
        .value(g_runtime->wgsl_ready)
        .Key("ticks")
        .value(g_runtime->ticks)
        .Key("digest")
        .value(core::StrView{g_runtime->state_digest})
        .Key("packs_mounted")
        .value(static_cast<u64>(g_runtime->packs_mounted))
        .Key("staged_scene")
        .value(core::StrView{g_runtime->staged_scene})
        .Key("active_slice")
        .value(core::StrView{g_runtime->active_slice})
        .Key("playing_slice")
        .value(g_runtime->playing_slice)
        .Key("state_loaded")
        .value(g_runtime->state_loaded)
        .Key("preset")
        .value(core::StrView{g_runtime->active_preset})
        .Key("aspect")
        .value(core::StrView{g_runtime->active_aspect})
        .Key("chunk_size")
        .value(static_cast<u64>(g_runtime->stream_chunk_size))
        .Key("max_cached_chunks")
        .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxCachedChunks))
        .Key("max_readahead_chunks")
        .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxReadaheadChunks))
        .Key("strict_on_demand")
        .value(true)
        .Key("bytes_streamed")
        .value(g_runtime->bytes_streamed);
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

} // namespace

WEB_HOST_KEEPALIVE const char* host_web_dispatch_embed_message(const char* message_json) {
    if (g_runtime == nullptr || message_json == nullptr) {
        return R"({"type":"embed:telemetry","ok":false,"error":"not initialized"})";
    }
    const auto parsed = core::json::ParseText(core::StrView{message_json});
    if (!parsed || !parsed->IsObject()) {
        g_runtime->embed_reply_json = R"({"type":"embed:telemetry","ok":false,"error":"invalid embed message"})";
        return g_runtime->embed_reply_json.c_str();
    }
    const auto* type_val = parsed->find("type");
    const core::StrView msg_type =
        (type_val != nullptr && type_val->AsString().has_value()) ? *type_val->AsString() : core::StrView{};
    const usize sep = msg_type.find(':');
    const core::StrView prefix =
        (sep != core::StrView::npos && sep > 0u) ? msg_type.substr(0u, sep) : core::StrView{"embed"};
    const core::StrView action = (sep != core::StrView::npos) ? msg_type.substr(sep + 1u) : msg_type;
    const std::string reply_type = std::string{prefix} + ":" + std::string{action.empty() ? "telemetry" : action};

    core::json::Writer writer;
    writer.BeginObject();
    if (action == "ready") {
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("streaming")
            .value(true)
            .Key("webgpu_supported")
            .value(g_runtime->webgpu_supported)
            .Key("backend")
            .value(core::StrView{g_runtime->backend_name})
            .Key("chunk_size")
            .value(static_cast<u64>(g_runtime->stream_chunk_size))
            .Key("max_cached_chunks")
            .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxCachedChunks))
            .Key("max_readahead_chunks")
            .value(static_cast<u64>(io::ChunkedRangeSource::kDefaultMaxReadaheadChunks))
            .Key("strict_on_demand")
            .value(true)
            .Key("zero_bundled_assets")
            .value(true);
    } else if (action == "mount-inputs") {
        const u32 mounted = MountInputPaths(*parsed);
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("mounted")
            .value(static_cast<u64>(mounted))
            .Key("packs_mounted")
            .value(static_cast<u64>(g_runtime->packs_mounted));
    } else if (action == "stage-scene" || action == "apply-settings") {
        CopyJsonString(*parsed, "scene", g_runtime->staged_scene);
        CopyJsonString(*parsed, "preset", g_runtime->active_preset);
        CopyJsonString(*parsed, "aspect", g_runtime->active_aspect);
        if (const auto* renderer = parsed->find("renderer"); renderer != nullptr && renderer->AsString().has_value()) {
            const std::string chosen{*renderer->AsString()};
            host_web_set_backend(chosen.c_str(), g_runtime->wgsl_ready ? 1 : 0);
        }
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("scene")
            .value(core::StrView{g_runtime->staged_scene})
            .Key("preset")
            .value(core::StrView{g_runtime->active_preset})
            .Key("aspect")
            .value(core::StrView{g_runtime->active_aspect})
            .Key("backend")
            .value(core::StrView{g_runtime->backend_name});
    } else if (action == "read-range") {
        const auto* bytes_val = parsed->find("bytes");
        const u64 delta = (bytes_val != nullptr && bytes_val->AsU64().has_value()) ? *bytes_val->AsU64() : 0u;
        g_runtime->bytes_streamed += delta;
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("chunk_size")
            .value(static_cast<u64>(g_runtime->stream_chunk_size))
            .Key("bytes_streamed")
            .value(g_runtime->bytes_streamed);
    } else if (action == "play-slice") {
        CopyJsonString(*parsed, "slice", g_runtime->active_slice);
        CopyJsonString(*parsed, "scene", g_runtime->staged_scene);
        g_runtime->playing_slice = true;
        if (g_runtime->active_slice.find("battle") != std::string::npos) {
            g_runtime->builtin_session.phase = SessionPhase::Battle;
        } else {
            g_runtime->builtin_session.phase = SessionPhase::Field;
        }
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("playing_slice")
            .value(true)
            .Key("slice")
            .value(core::StrView{g_runtime->active_slice});
    } else if (action == "load-state") {
        CopyJsonString(*parsed, "state_id", g_runtime->active_state_id);
        g_runtime->state_loaded = true;
        g_runtime->snapshot_ok = true;
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("state_loaded")
            .value(true)
            .Key("state_id")
            .value(core::StrView{g_runtime->active_state_id});
    } else if (action == "unload-state") {
        g_runtime->playing_slice = false;
        g_runtime->state_loaded = false;
        g_runtime->staged_scene.clear();
        g_runtime->active_slice.clear();
        g_runtime->active_state_id.clear();
        g_runtime->builtin_session.Reset();
        writer.Key("type")
            .value(core::StrView{reply_type})
            .Key("ok")
            .value(true)
            .Key("state_loaded")
            .value(false)
            .Key("playing_slice")
            .value(false);
    } else {
        WriteTelemetryReply(writer, prefix, action == "telemetry");
    }
    writer.EndObject();
    g_runtime->embed_reply_json = writer.Take();
    return g_runtime->embed_reply_json.c_str();
}

void host_web_shutdown() {
    web::StopMainLoop();
    if (g_runtime != nullptr) {
        if (g_runtime->host != nullptr) g_runtime->host->Unload();
        if (g_runtime->device != nullptr) {
            if (g_runtime->device->Valid(g_runtime->vertex_buffer)) {
                g_runtime->device->DestroyBuffer(g_runtime->vertex_buffer);
            }
            if (g_runtime->device->Valid(g_runtime->scene_pso)) {
                g_runtime->device->DestroyPipeline(g_runtime->scene_pso);
            }
        }
    }
    g_runtime.reset();
}

} // extern "C"

int main() {
    return 0;
}
