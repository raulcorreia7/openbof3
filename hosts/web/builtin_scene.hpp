#pragma once

// The built-in scene is available when the browser has no playable content mounted.
#include <engine/core/constants.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace web {

using core::f32;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

enum class SessionPhase : u8 {
    Title = 0,
    Field = 1,
    Battle = 2,
    Menu = 3,
};

[[nodiscard]] inline core::StrView PhaseName(SessionPhase phase) noexcept {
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

[[nodiscard]] inline SessionPhase ConfirmTransition(SessionPhase phase) noexcept {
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
    // The full object is serialized and hashed, including the final alignment word.
    u32 reserved = 0u;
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
        MoveActors(tick, sim::DigitalMoveAxes(input_mask));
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
        // The serialized session uses 3 for Menu. The presentation contract reserves 3 for Casting.
        using Phase = contract::PresentationPhase;
        const auto presentation = phase == SessionPhase::Field    ? Phase::Field
                                  : phase == SessionPhase::Battle ? Phase::Battle
                                                                  : Phase::Menu;
        frame.environment.presentation_phase = static_cast<u8>(presentation);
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

} // namespace web
