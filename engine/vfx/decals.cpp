#include <engine/vfx/decals.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vfx {
namespace {

[[nodiscard]] f32 Dot(FVec3 a, FVec3 b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

} // namespace

void DecalRing::SetCap(usize cap) noexcept {
    m_cap = std::min(cap, kMaxWorldDecals);
    if (m_cursor >= m_cap) m_cursor = 0u;
}

void DecalRing::Clear() noexcept {
    m_slots.fill(WorldDecal{});
    m_cursor = 0u;
}

bool DecalRing::Spawn(const DecalRequest& req) noexcept {
    if (m_cap == 0u) return false;
    if (!req.surface_mask.Has(SurfaceMask::SceneSurface)) return false;
    if (Dot(req.surface_normal, req.decal_normal) < kDecalClipCos60) return false;

    const usize slot_idx = m_cursor;
    m_cursor = (m_cursor + 1u) % m_cap;
    m_slots[slot_idx] = WorldDecal{
        .pos = req.pos,
        .normal = req.surface_normal,
        .radius = std::max(req.radius, 0.05f),
        .age_sec = 0.0f,
        .life_sec = std::max(req.life_sec, 0.1f),
        .color_rgba = req.color_rgba,
        .kind = req.kind,
        .active = true,
    };
    return true;
}

void DecalRing::Step(f32 dt_sec) noexcept {
    if (!(dt_sec > 0.0f)) return;
    for (usize i = 0u; i < m_cap; ++i) {
        if (!m_slots[i].active) continue;
        m_slots[i].age_sec += dt_sec;
        if (m_slots[i].age_sec >= m_slots[i].life_sec) m_slots[i].active = false;
    }
}

usize DecalRing::ActiveCount() const noexcept {
    usize n = 0u;
    for (usize i = 0u; i < m_cap; ++i) {
        if (m_slots[i].active) ++n;
    }
    return n;
}

std::span<StripVertex> BuildTerrainRingStrip(core::Arena& arena, const SceneQuery& scene, FVec3 center, f32 radius,
                                             f32 half_width, usize segments, f32 normal_bias) noexcept {
    const usize segs = std::clamp(segments, kMinStripSegments, kMaxStripSegments);
    // Reserve up to 2x verts for adaptive vertical stair-riser splits.
    const usize max_verts = (segs * 2u + 2u) * 2u;
    auto buf = arena.AllocSpanNoZero<StripVertex>(max_verts);
    if (buf.size() < 4u) return {};

    const f32 inner_r = std::max(0.0f, radius - half_width);
    const f32 outer_r = radius + half_width;
    const f32 two_pi = 2.0f * std::numbers::pi_v<f32>;

    usize written = 0u;
    bool has_prev = false;
    f32 prev_h = 0.0f;

    for (usize i = 0u; i <= segs; ++i) {
        const f32 u = static_cast<f32>(i) / static_cast<f32>(segs);
        const f32 ang = u * two_pi;
        const f32 ca = std::cos(ang);
        const f32 sa = std::sin(ang);

        const SurfaceHit hi = scene.SampleGround(center.x + ca * inner_r, center.z + sa * inner_r);
        const SurfaceHit ho = scene.SampleGround(center.x + ca * outer_r, center.z + sa * outer_r);
        const f32 yi = hi.hit ? hi.height : center.y;
        const f32 yo = ho.hit ? ho.height : center.y;
        const FVec3 ni = hi.hit ? hi.normal : FVec3{0.0f, 1.0f, 0.0f};
        const FVec3 no = ho.hit ? ho.normal : FVec3{0.0f, 1.0f, 0.0f};

        if (has_prev && std::abs(yi - prev_h) > kTerrainSplitDeltaY && written + 4u <= max_verts) {
            // Insert vertical riser split vertices where elevation jumps steeply.
            buf[written++] = StripVertex{
                FVec3{center.x + ca * inner_r + ni.x * normal_bias, prev_h + ni.y * normal_bias,
                      center.z + sa * inner_r + ni.z * normal_bias},
                u,
                0.0f,
                1.0f,
            };
            buf[written++] = StripVertex{
                FVec3{center.x + ca * outer_r + no.x * normal_bias, prev_h + no.y * normal_bias,
                      center.z + sa * outer_r + no.z * normal_bias},
                u,
                1.0f,
                1.0f,
            };
        }
        if (written + 2u > max_verts) break;
        buf[written++] = StripVertex{
            FVec3{center.x + ca * inner_r + ni.x * normal_bias, yi + ni.y * normal_bias,
                  center.z + sa * inner_r + ni.z * normal_bias},
            u,
            0.0f,
            1.0f,
        };
        buf[written++] = StripVertex{
            FVec3{center.x + ca * outer_r + no.x * normal_bias, yo + no.y * normal_bias,
                  center.z + sa * outer_r + no.z * normal_bias},
            u,
            1.0f,
            1.0f,
        };
        prev_h = yi;
        has_prev = true;
    }
    return buf.first(written);
}

} // namespace vfx
