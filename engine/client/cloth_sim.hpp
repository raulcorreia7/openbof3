#pragma once

// Client-side XPBD Verlet cloth solver supporting chains and grids, distance and bend
// constraints, socket pin attachments, capsule colliders, wind/velocity drag, and
// fixed substeps with zero steady-state allocations.

#include <engine/client/visual_registry.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <span>
#include <vector>

namespace client {

using core::f32;
using core::StrID;
using core::u32;
using core::usize;
using core::Vec3;

inline constexpr f32 kDefaultGravityY = -9.81f;
inline constexpr f32 kDefaultClothDamping = 0.02f;
inline constexpr f32 kDefaultVelocityDrag = 0.35f;
inline constexpr f32 kDefaultBendCompliance = 0.01f;
inline constexpr u32 kDefaultClothSubsteps = 4u;
inline constexpr u32 kDefaultClothIterations = 2u;
inline constexpr f32 kDefaultClothFixedDt = 1.0f / 60.0f;
inline constexpr f32 kDefaultMaxFrameDt = 0.05f;
inline constexpr f32 kDefaultCapsuleRadius = 0.1f;

struct ClothPin {
    u32 particle_index = 0u;
    StrID socket_id{};
    Vec3 local_offset{0.0f, 0.0f, 0.0f};
    Vec3 world_target{0.0f, 0.0f, 0.0f};
};

struct ClothCapsule {
    Vec3 a{0.0f, 0.0f, 0.0f};
    Vec3 b{0.0f, 0.0f, 0.0f};
    f32 radius = kDefaultCapsuleRadius;
};

struct ClothConstraint {
    u32 a = 0u;
    u32 b = 0u;
    f32 rest_length = 0.0f;
    f32 compliance = 0.0f;
    f32 lambda = 0.0f;
    bool is_bend = false;
};

struct ClothConfig {
    Vec3 gravity{0.0f, kDefaultGravityY, 0.0f};
    f32 damping = kDefaultClothDamping;
    f32 wind_drag = 1.0f;
    f32 velocity_drag = kDefaultVelocityDrag;
    f32 stretch_compliance = 0.0f;
    f32 bend_compliance = kDefaultBendCompliance;
    u32 substeps = kDefaultClothSubsteps;
    u32 solver_iterations = kDefaultClothIterations;
    f32 fixed_dt = kDefaultClothFixedDt;
    f32 max_frame_dt = kDefaultMaxFrameDt;
};

class ClothSolver {
public:
    void SetConfig(const ClothConfig& config) noexcept { m_config = config; }
    [[nodiscard]] const ClothConfig& Config() const noexcept { return m_config; }

    void InitChain(u32 count, const Vec3& start, const Vec3& step, f32 particle_mass = 1.0f);
    void InitGrid(u32 width, u32 height, const Vec3& origin, const Vec3& right_step, const Vec3& down_step,
                  f32 particle_mass = 1.0f);

    void ReserveColliders(usize capacity);
    void ClearColliders() noexcept;
    void AddCapsuleCollider(const ClothCapsule& capsule);

    void AddPin(u32 particle_index, StrID socket_id = {}, const Vec3& local_offset = Vec3{0.0f});
    void SetPinTarget(u32 particle_index, const Vec3& world_pos) noexcept;
    void SetSocketTransform(StrID socket_id, const SocketTransform& xform) noexcept;

    void Step(f32 dt_sec, const Vec3& wind_velocity = Vec3{0.0f}, const Vec3& owner_velocity = Vec3{0.0f}) noexcept;

    [[nodiscard]] std::span<const Vec3> Positions() const noexcept { return m_positions; }
    [[nodiscard]] std::span<const ClothConstraint> Constraints() const noexcept { return m_constraints; }
    [[nodiscard]] std::span<const ClothPin> Pins() const noexcept { return m_pins; }
    [[nodiscard]] usize ParticleCount() const noexcept { return m_positions.size(); }
    [[nodiscard]] usize ConstraintCount() const noexcept { return m_constraints.size(); }

private:
    void ResetState() noexcept;
    void AddConstraint(u32 a, u32 b, f32 compliance, bool is_bend);
    void RunSubstep(f32 h, const Vec3& wind_velocity, const Vec3& owner_velocity) noexcept;
    void SolveConstraints(f32 h) noexcept;
    void SolveCapsules() noexcept;
    void ApplyPins() noexcept;

    ClothConfig m_config{};
    std::vector<Vec3> m_positions;
    std::vector<Vec3> m_prev_positions;
    std::vector<f32> m_inv_mass;
    std::vector<ClothConstraint> m_constraints;
    std::vector<ClothPin> m_pins;
    std::vector<ClothCapsule> m_colliders;
    f32 m_accumulator = 0.0f;
};

} // namespace client
