#pragma once

#include "sandbox_state.hpp"

#include <cstdio>
#include <span>

namespace sandbox {

inline constexpr f32 kFieldX = 0.05f;
inline constexpr f32 kFieldY = 266.0f / 1800.0f;
inline constexpr f32 kFieldW = 0.90f;
inline constexpr f32 kFieldH = 0.76f;

struct QuadBuffer {
    std::array<EngineQuad, 96u> quads{};
    usize count = 0u;

    void add(f32 x, f32 y, f32 w, f32 h, EngineColor color, u32 layer) {
        if (count >= quads.size()) return;
        quads[count++] = EngineQuad{x, y, w, h, color, layer};
    }
};

inline f32 field_to_screen_x(f32 x) noexcept {
    return kFieldX + (x / kFieldWidth) * kFieldW;
}

inline f32 field_to_screen_y(f32 z) noexcept {
    return kFieldY + (z / kFieldDepth) * kFieldH;
}

inline void append_field_and_beacons(QuadBuffer& buffer, const std::array<RoverMotion, kBodyCount>& bodies,
                                     const RoverMotion* player) {
    buffer.add(kFieldX - 0.014f, kFieldY - 0.014f, kFieldW + 0.028f, kFieldH + 0.028f,
               EngineColor{0.16f, 0.36f, 0.42f, 1.0f}, 0u);
    buffer.add(kFieldX, kFieldY, kFieldW, kFieldH, EngineColor{0.055f, 0.10f, 0.115f, 1.0f}, 1u);
    for (u32 i = 1u; i < 8u; ++i) {
        const f32 t = static_cast<f32>(i) / 8.0f;
        buffer.add(kFieldX + t * kFieldW - 0.0008f, kFieldY, 0.0016f, kFieldH, EngineColor{0.10f, 0.23f, 0.25f, 0.65f},
                   2u);
    }
    for (u32 i = 1u; i < 6u; ++i) {
        const f32 t = static_cast<f32>(i) / 6.0f;
        buffer.add(kFieldX, kFieldY + t * kFieldH - 0.0008f, kFieldW, 0.0016f, EngineColor{0.10f, 0.23f, 0.25f, 0.65f},
                   2u);
    }

    const f32 pulse = 1.0f + 0.12f * std::sin(static_cast<f32>(player ? player->steps : 0u) * 0.12f);
    for (const auto& beacon : bodies) {
        if (beacon.role != kRoleBeacon || beacon.state == 0u) continue;
        const f32 cx = field_to_screen_x(beacon.x);
        const f32 cy = field_to_screen_y(beacon.z);
        const f32 half = 0.016f * pulse;
        buffer.add(cx - half * 1.5f, cy - half * 1.5f, half * 3.0f, half * 3.0f, EngineColor{1.0f, 0.72f, 0.15f, 0.22f},
                   3u);
        buffer.add(cx - half, cy - half, half * 2.0f, half * 2.0f, EngineColor{1.0f, 0.82f, 0.25f, 1.0f}, 4u);
        buffer.add(cx - half * 0.45f, cy - half * 0.45f, half * 0.9f, half * 0.9f,
                   EngineColor{1.0f, 0.98f, 0.82f, 1.0f}, 5u);
    }
}

inline EngineTriangle2D append_rover_body_and_heading(QuadBuffer& buffer, const RoverMotion& player) {
    const f32 cx = field_to_screen_x(player.x);
    const f32 cy = field_to_screen_y(player.z);
    constexpr f32 body_w = 0.030f;
    constexpr f32 body_h = 0.020f;
    constexpr f32 wheel_w = 9.0f / 1280.0f;
    constexpr f32 wheel_h = 5.0f / 720.0f;
    const EngineColor dark{0.03f, 0.04f, 0.05f, 1.0f};
    buffer.add(cx - body_w * 0.5f - 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
    buffer.add(cx + body_w * 0.5f - wheel_w + 0.004f, cy - body_h * 0.5f - 0.006f, wheel_w, wheel_h, dark, 6u);
    buffer.add(cx - body_w * 0.5f - 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
    buffer.add(cx + body_w * 0.5f - wheel_w + 0.004f, cy + body_h * 0.5f - 0.002f, wheel_w, wheel_h, dark, 6u);
    buffer.add(cx - body_w * 0.5f, cy - body_h * 0.5f, body_w, body_h, EngineColor{0.18f, 0.76f, 0.88f, 1.0f}, 7u);
    buffer.add(cx - body_w * 0.18f, cy - body_h * 0.28f, body_w * 0.36f, body_h * 0.38f,
               EngineColor{0.72f, 0.96f, 1.0f, 1.0f}, 8u);

    f32 sdx = player.vx / kFieldWidth * kFieldW;
    f32 sdz = player.vz / kFieldDepth * kFieldH;
    const f32 slen = std::hypot(sdx, sdz);
    if (slen < 0.0001f) {
        sdx = 0.0f;
        sdz = -1.0f;
    } else {
        sdx /= slen;
        sdz /= slen;
    }
    return EngineTriangle2D{
        EnginePoint2D{cx + sdx * 0.030f, cy + sdz * 0.042f},
        EnginePoint2D{cx - sdx * 0.010f - sdz * 0.012f, cy - sdz * 0.014f + sdx * 0.016f},
        EnginePoint2D{cx - sdx * 0.010f + sdz * 0.012f, cy - sdz * 0.014f - sdx * 0.016f},
        EngineColor{0.90f, 0.99f, 1.0f, 0.95f},
        9u,
    };
}

inline void submit_rover_hud(const EngineServices* services, const RoverMotion* player,
                             std::span<const EngineTriangle2D> triangles) {
    const u32 collected = player ? player->state : 0u;
    const bool cleared = collected >= kBeaconCount;
    std::array<char, 32> score_buf{};
    std::snprintf(score_buf.data(), score_buf.size(), "BEACONS %u/%u", collected, kBeaconCount);

    std::array<EngineLabel2D, 4u> labels{};
    usize label_count = 0u;
    labels[label_count++] =
        EngineLabel2D{0.05f, 0.03f, 0.038f, "HORIZON ROVER", EngineColor{0.60f, 0.95f, 1.0f, 1.0f}, 10u};
    labels[label_count++] =
        EngineLabel2D{0.74f, 0.03f, 0.032f, score_buf.data(), EngineColor{1.0f, 0.86f, 0.38f, 1.0f}, 10u};
    labels[label_count++] = EngineLabel2D{
        0.05f, 0.93f, 0.024f, "ARROWS / WASD MOVE   CONFIRM RESET", EngineColor{0.72f, 0.84f, 0.90f, 0.9f}, 10u};
    if (cleared) {
        labels[label_count++] = EngineLabel2D{
            0.32f, 0.48f, 0.050f, "FIELD CLEAR - CONFIRM TO RESET", EngineColor{1.0f, 0.90f, 0.50f, 1.0f}, 11u};
    }

    const std::array<EngineCounter, 4u> counters{{
        {"beacons", static_cast<usize>(collected)},
        {"total_beacons", static_cast<usize>(kBeaconCount)},
        {"steps", static_cast<usize>(player ? player->steps : 0u)},
        {"resets", static_cast<usize>(player ? player->resets : 0u)},
    }};

    const EngineFrameHud hud{
        triangles.data(),
        triangles.size(),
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

inline void render_rover(const EngineServices* services, const SandboxState& state) {
    EngineGameInput input{};
    if (!services->read_input(services->host, &input) || !input.width || !input.height) return;

    QuadBuffer buffer{};
    const auto* player = find_player(state.bodies);
    append_field_and_beacons(buffer, state.bodies, player);

    std::array<EngineTriangle2D, 2u> triangles{};
    usize tri_count = 0u;
    if (player) {
        triangles[tri_count++] = append_rover_body_and_heading(buffer, *player);
    }

    const EngineDrawList frame{
        EngineColor{0.035f, 0.055f, 0.075f, 1.0f},
        buffer.quads.data(),
        buffer.count,
    };
    if (!services->draw_2d(services->host, &frame)) return;
    if (!engine_supports_frame_hud(services)) return;
    submit_rover_hud(services, player, std::span(triangles).first(tri_count));
}

} // namespace sandbox
