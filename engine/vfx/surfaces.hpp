#pragma once

#include <engine/vfx/types.hpp>

#include <array>

namespace vfx {

enum class CombineMode : u8 {
    Average = 0,
    Min = 1,
    Multiply = 2,
    Max = 3,
};

struct SurfaceResponse {
    SurfaceId id = SurfaceId::Stone;
    f32 restitution = 0.15f;
    f32 friction = 0.8f;
    f32 drag = 0.0f;
    CombineMode restitution_combine = CombineMode::Average;
    CombineMode friction_combine = CombineMode::Average;
    u8 impact_burst_max = 6u;
    u8 footstep_burst_max = 2u;
    u8 settle_max = 8u;
    u8 decal_kind = 0u;
    u8 allow_scorch = 1u;
    u8 glint_hint = 0u;
    f32 decal_life_sec = 20.0f;
    Flags<SurfaceMask> mask{SurfaceMask::Solid | SurfaceMask::SceneSurface};
};

struct CombinedContact {
    f32 restitution = 0.0f;
    f32 friction = 0.5f;
};

class SurfaceMatrix {
public:
    SurfaceMatrix() noexcept;
    void Set(SurfaceId id, const SurfaceResponse& row) noexcept;
    [[nodiscard]] const SurfaceResponse& Get(SurfaceId id) const noexcept;
    [[nodiscard]] CombinedContact Combine(f32 particle_e, f32 particle_mu, CombineMode e_mode, CombineMode mu_mode,
                                          SurfaceId surface) const noexcept;
    [[nodiscard]] static f32 CombineScalar(f32 a, f32 b, CombineMode mode) noexcept;

private:
    std::array<SurfaceResponse, static_cast<usize>(SurfaceId::Count)> m_rows{};
};

} // namespace vfx
