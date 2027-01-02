#pragma once

#include <engine/vfx/types.hpp>

#include <array>
#include <vector>

namespace vfx {

inline constexpr usize kMaxFluidMotors = 64u;
inline constexpr usize kMaxRippleImpulses = 8u;
inline constexpr u16 kWorldFieldDimDiorama = 128u;
inline constexpr u16 kWorldFieldDimModern = 64u;
inline constexpr f32 kDefaultCellSizeM = 0.25f;
inline constexpr f32 kDefaultMaxSpeedMps = 16.0f;
inline constexpr f32 kMaxCflRipple = 0.70710678f;

struct FlowMotor {
    ForceKind kind = ForceKind::Directional;
    FVec3 pos{};
    FVec3 dir{1.0f, 0.0f, 0.0f};
    f32 radius = 2.0f;
    f32 strength = 1.0f;
    f32 inner_radius = 0.0f;
    u8 active = 1u;
};

struct DipoleWake {
    f32 x = 0.0f;
    f32 z = 0.0f;
    f32 vx = 0.0f;
    f32 vz = 0.0f;
    f32 radius = 0.6f;
    u8 active = 1u;
};

struct RippleImpulse {
    f32 x = 0.0f;
    f32 z = 0.0f;
    f32 strength = 0.0f;
    f32 radius = 0.5f;
    u8 active = 1u;
};

struct FlowSample {
    f32 vx = 0.0f;
    f32 vz = 0.0f;
};

class WorldField {
public:
    void Init(const FluidGridDesc& desc) noexcept;
    void InitForPreset(QualityPreset preset, HardwareTier tier = HardwareTier::TierA) noexcept;
    void Clear() noexcept;
    void ResetEpoch() noexcept;

    void SetGlobalWind(f32 vx, f32 vz) noexcept {
        m_wind_x = vx;
        m_wind_z = vz;
    }
    void SetOrigin(f32 center_x, f32 center_z) noexcept;
    void SetObstacle(u32 gx, u32 gz, u8 sdf_val) noexcept;
    void ClearMotors() noexcept { m_motor_count = 0u; }
    bool AddMotor(const FlowMotor& motor) noexcept;
    bool AddDipoleWake(const DipoleWake& wake) noexcept;
    void ClearDipoles() noexcept { m_dipole_count = 0u; }
    bool AddRippleImpulse(const RippleImpulse& impulse) noexcept;
    void ClearRipples() noexcept { m_ripple_count = 0u; }

    void Step(f32 dt_sec, f32 time_sec = 0.0f) noexcept;

    [[nodiscard]] FlowSample SampleVelocity(f32 world_x, f32 world_z) const noexcept;
    [[nodiscard]] FlowSample SampleExportedWind(f32 world_x, f32 world_z) const noexcept;
    [[nodiscard]] f32 SampleRippleHeight(f32 world_x, f32 world_z) const noexcept;
    [[nodiscard]] FlowSample EvalBridsonCurl(f32 world_x, f32 world_z, f32 time_sec, f32 obstacle_dist) const noexcept;

    [[nodiscard]] f32 ComputeDivergenceRms() const noexcept;
    [[nodiscard]] f32 ComputeKineticEnergy() const noexcept;
    [[nodiscard]] bool HasNonFinite() const noexcept;
    [[nodiscard]] usize VramFootprintBytes() const noexcept;
    [[nodiscard]] u16 Width() const noexcept { return m_desc.width; }
    [[nodiscard]] u16 Height() const noexcept { return m_desc.height; }
    [[nodiscard]] u32 Epoch() const noexcept { return m_epoch; }

private:
    [[nodiscard]] usize Idx(u32 x, u32 z) const noexcept {
        return static_cast<usize>(z) * static_cast<usize>(m_desc.width) + static_cast<usize>(x);
    }
    void RebaseScroll(i32 shift_x, i32 shift_z) noexcept;
    void InjectMotorsAndDipoles(f32 dt_sec) noexcept;
    void DiffuseVelocity(f32 dt_sec) noexcept;
    void ProjectPressure(u16 iters) noexcept;
    void AdvectVelocity(f32 dt_sec) noexcept;
    void ApplyVorticityAndDrag(f32 dt_sec) noexcept;
    void StepRipples(f32 dt_sec) noexcept;

    FluidGridDesc m_desc{};
    i32 m_origin_cell_x = 0;
    i32 m_origin_cell_z = 0;
    f32 m_wind_x = 0.0f;
    f32 m_wind_z = 0.0f;
    u32 m_epoch = 1u;
    bool m_active = false;

    std::vector<f32> m_vx{};
    std::vector<f32> m_vz{};
    std::vector<f32> m_vx_tmp{};
    std::vector<f32> m_vz_tmp{};
    std::vector<f32> m_pressure{};
    std::vector<f32> m_divergence{};
    std::vector<f32> m_ripple_curr{};
    std::vector<f32> m_ripple_prev{};
    std::vector<f32> m_export_vx{};
    std::vector<f32> m_export_vz{};
    std::vector<u8> m_obstacle_sdf{};

    std::array<FlowMotor, kMaxFluidMotors> m_motors{};
    usize m_motor_count = 0u;
    std::array<DipoleWake, kMaxFluidMotors> m_dipoles{};
    usize m_dipole_count = 0u;
    std::array<RippleImpulse, kMaxRippleImpulses> m_ripples{};
    usize m_ripple_count = 0u;
};

} // namespace vfx
