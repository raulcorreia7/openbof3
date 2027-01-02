#include <engine/vfx/surfaces.hpp>

#include <algorithm>

namespace vfx {

SurfaceMatrix::SurfaceMatrix() noexcept {
    using S = SurfaceId;
    using M = SurfaceMask;
    m_rows[static_cast<usize>(S::Stone)] = SurfaceResponse{
        .id = S::Stone,
        .restitution = 0.15f,
        .friction = 0.82f,
        .impact_burst_max = 10u,
        .footstep_burst_max = 2u,
        .settle_max = 8u,
        .decal_kind = 0u,
        .allow_scorch = 1u,
        .glint_hint = 1u,
        .decal_life_sec = 40.0f,
        .mask = M::Solid | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::Wood)] = SurfaceResponse{
        .id = S::Wood,
        .restitution = 0.25f,
        .friction = 0.60f,
        .impact_burst_max = 8u,
        .footstep_burst_max = 1u,
        .settle_max = 8u,
        .decal_kind = 4u,
        .allow_scorch = 1u,
        .glint_hint = 0u,
        .decal_life_sec = 30.0f,
        .mask = M::Solid | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::DirtGrass)] = SurfaceResponse{
        .id = S::DirtGrass,
        .restitution = 0.05f,
        .friction = 0.90f,
        .impact_burst_max = 11u,
        .footstep_burst_max = 3u,
        .settle_max = 8u,
        .decal_kind = 6u,
        .allow_scorch = 1u,
        .glint_hint = 0u,
        .decal_life_sec = 25.0f,
        .mask = M::Solid | M::Porous | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::Water)] = SurfaceResponse{
        .id = S::Water,
        .restitution = 0.0f,
        .friction = 0.60f,
        .drag = 2.4f,
        .impact_burst_max = 12u,
        .footstep_burst_max = 3u,
        .settle_max = 0u,
        .decal_kind = 2u,
        .allow_scorch = 0u,
        .glint_hint = 2u,
        .decal_life_sec = 7.0f,
        .mask = M::Water | M::Porous | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::Crystal)] = SurfaceResponse{
        .id = S::Crystal,
        .restitution = 0.60f,
        .friction = 0.22f,
        .impact_burst_max = 9u,
        .footstep_burst_max = 3u,
        .settle_max = 6u,
        .decal_kind = 3u,
        .allow_scorch = 0u,
        .glint_hint = 3u,
        .decal_life_sec = 30.0f,
        .mask = M::Solid | M::Reflective | M::Emissive | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::Metal)] = SurfaceResponse{
        .id = S::Metal,
        .restitution = 0.45f,
        .friction = 0.20f,
        .impact_burst_max = 12u,
        .footstep_burst_max = 2u,
        .settle_max = 4u,
        .decal_kind = 4u,
        .allow_scorch = 0u,
        .glint_hint = 4u,
        .decal_life_sec = 20.0f,
        .mask = M::Solid | M::Reflective | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::IceSnow)] = SurfaceResponse{
        .id = S::IceSnow,
        .restitution = 0.08f,
        .friction = 0.10f,
        .impact_burst_max = 8u,
        .footstep_burst_max = 2u,
        .settle_max = 6u,
        .decal_kind = 5u,
        .allow_scorch = 0u,
        .glint_hint = 2u,
        .decal_life_sec = 9.0f,
        .mask = M::Solid | M::Slippery | M::SceneSurface,
    };
    m_rows[static_cast<usize>(S::Lava)] = SurfaceResponse{
        .id = S::Lava,
        .restitution = 0.0f,
        .friction = 0.40f,
        .drag = 3.2f,
        .impact_burst_max = 10u,
        .footstep_burst_max = 2u,
        .settle_max = 0u,
        .decal_kind = 0u,
        .allow_scorch = 1u,
        .glint_hint = 5u,
        .decal_life_sec = 2.5f,
        .mask = M::Lava | M::Emissive | M::SceneSurface,
    };
}

void SurfaceMatrix::Set(SurfaceId id, const SurfaceResponse& row) noexcept {
    const usize idx = static_cast<usize>(id);
    if (idx < m_rows.size()) m_rows[idx] = row;
}

const SurfaceResponse& SurfaceMatrix::Get(SurfaceId id) const noexcept {
    const usize idx = static_cast<usize>(id);
    return m_rows[idx < m_rows.size() ? idx : 0u];
}

f32 SurfaceMatrix::CombineScalar(f32 a, f32 b, CombineMode mode) noexcept {
    switch (mode) {
    case CombineMode::Average:
        return 0.5f * (a + b);
    case CombineMode::Min:
        return std::min(a, b);
    case CombineMode::Multiply:
        return a * b;
    case CombineMode::Max:
        return std::max(a, b);
    }
    return 0.5f * (a + b);
}

CombinedContact SurfaceMatrix::Combine(f32 particle_e, f32 particle_mu, CombineMode e_mode, CombineMode mu_mode,
                                       SurfaceId surface) const noexcept {
    const auto& row = Get(surface);
    const auto eff_e =
        static_cast<CombineMode>(std::max(static_cast<u8>(e_mode), static_cast<u8>(row.restitution_combine)));
    const auto eff_mu =
        static_cast<CombineMode>(std::max(static_cast<u8>(mu_mode), static_cast<u8>(row.friction_combine)));
    return CombinedContact{
        .restitution = std::clamp(CombineScalar(particle_e, row.restitution, eff_e), 0.0f, 1.0f),
        .friction = std::clamp(CombineScalar(particle_mu, row.friction, eff_mu), 0.0f, 1.0f),
    };
}

} // namespace vfx
