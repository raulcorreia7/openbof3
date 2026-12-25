#pragma once

// 2.5D shallow-water ripple heightfield, 2D incompressible Eulerian stable fluids,
// and coupled smoke/fire simulation with thermal buoyancy, vorticity confinement,
// and blackbody Kelvin to HDR linear RGB emission. Zero steady-state allocations.

#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <vector>

namespace client {

using core::f32;
using core::Span;
using core::u32;
using core::usize;
using core::Vec3;

inline constexpr f32 kDefaultShallowWaveSpeed = 4.0f;
inline constexpr f32 kDefaultShallowDamping = 0.992f;
inline constexpr f32 kDefaultShallowFoamThreshold = 0.25f;
inline constexpr f32 kMinFluidCellSize = 1e-3f;
inline constexpr f32 kDefaultFluidViscosity = 0.0f;
inline constexpr f32 kDefaultFluidDiffusion = 0.0f;
inline constexpr u32 kDefaultFluidJacobiIters = 16u;
inline constexpr f32 kDefaultAmbientTempKelvin = 300.0f;
inline constexpr f32 kDefaultIgnitionTempKelvin = 600.0f;
inline constexpr f32 kDefaultFuelHeatKelvin = 2400.0f;
inline constexpr f32 kDefaultSmokeBuoyancyAlpha = 0.003f;
inline constexpr f32 kDefaultSmokeBuoyancyBeta = 0.01f;
inline constexpr f32 kDefaultVorticityEps = 2.5f;
inline constexpr f32 kDefaultBurnRate = 1.5f;
inline constexpr f32 kDefaultCoolingRate = 0.35f;
inline constexpr f32 kDefaultSootProduction = 0.45f;
inline constexpr f32 kMinBlackbodyKelvin = 1000.0f;
inline constexpr f32 kMaxBlackbodyKelvin = 40000.0f;
inline constexpr f32 kLumaWeightR = 0.2126f;
inline constexpr f32 kLumaWeightG = 0.7152f;
inline constexpr f32 kLumaWeightB = 0.0722f;

// Converts a blackbody temperature in Kelvin into HDR linear RGB radiance.
[[nodiscard]] Vec3 BlackbodyKelvinToLinearRgb(f32 kelvin, f32 intensity = 1.0f) noexcept;

// 2.5D shallow-water ripple heightfield with impulse injection, wave propagation,
// surface normal reconstruction, and foam factor output.
class ShallowWaterSim {
public:
    ShallowWaterSim() = default;

    void Resize(u32 width, u32 height, f32 cell_size = 1.0f) {
        m_width = width;
        m_height = height;
        m_cell_size = std::max(cell_size, kMinFluidCellSize);
        const usize n = static_cast<usize>(width) * static_cast<usize>(height);
        m_prev.assign(n, 0.0f);
        m_curr.assign(n, 0.0f);
        m_next.assign(n, 0.0f);
        m_normals.assign(n, Vec3{0.0f, 1.0f, 0.0f});
        m_foam.assign(n, 0.0f);
    }
    void Clear() noexcept {
        std::ranges::fill(m_prev, 0.0f);
        std::ranges::fill(m_curr, 0.0f);
        std::ranges::fill(m_next, 0.0f);
        std::ranges::fill(m_normals, Vec3{0.0f, 1.0f, 0.0f});
        std::ranges::fill(m_foam, 0.0f);
    }

    void AddImpulse(u32 cx, u32 cy, f32 strength, u32 radius = 1u) noexcept;
    void Step(f32 dt, f32 wave_speed = kDefaultShallowWaveSpeed, f32 damping = kDefaultShallowDamping) noexcept;

    [[nodiscard]] u32 Width() const noexcept { return m_width; }
    [[nodiscard]] u32 Height() const noexcept { return m_height; }
    [[nodiscard]] f32 CellSize() const noexcept { return m_cell_size; }
    [[nodiscard]] f32 HeightAt(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_curr[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] Vec3 NormalAt(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_normals[static_cast<usize>(y) * m_width + x] : Vec3{0.0f, 1.0f, 0.0f};
    }
    [[nodiscard]] f32 FoamAt(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_foam[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 TotalVolume() const noexcept {
        f32 s = 0.0f;
        for (f32 h : m_curr) s += h;
        return s;
    }
    [[nodiscard]] f32 PeakAbsHeight() const noexcept {
        f32 p = 0.0f;
        for (f32 h : m_curr) p = std::max(p, std::abs(h));
        return p;
    }

    [[nodiscard]] Span<const f32> Heights() const noexcept { return m_curr; }
    [[nodiscard]] Span<const Vec3> Normals() const noexcept { return m_normals; }
    [[nodiscard]] Span<const f32> Foam() const noexcept { return m_foam; }

private:
    void RecomputeNormalsAndFoam(f32 dt) noexcept;

    u32 m_width = 0u;
    u32 m_height = 0u;
    f32 m_cell_size = 1.0f;
    std::vector<f32> m_prev;
    std::vector<f32> m_curr;
    std::vector<f32> m_next;
    std::vector<Vec3> m_normals;
    std::vector<f32> m_foam;
};

// 2D incompressible Eulerian stable-fluids solver (advect, forces, divergence,
// Jacobi pressure solve, gradient subtract).
class EulerianFluidSim {
public:
    EulerianFluidSim() = default;

    void Resize(u32 width, u32 height) {
        m_width = width;
        m_height = height;
        const usize n = static_cast<usize>(width) * static_cast<usize>(height);
        for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_dens, &m_dens_prev, &m_div, &m_pressure})
            v->assign(n, 0.0f);
    }
    void Clear() noexcept {
        for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_dens, &m_dens_prev, &m_div, &m_pressure}) {
            std::ranges::fill(*v, 0.0f);
        }
    }

    void AddForce(u32 x, u32 y, f32 fx, f32 fy) noexcept {
        if (x < m_width && y < m_height) {
            const usize i = static_cast<usize>(y) * m_width + x;
            m_u[i] += fx;
            m_v[i] += fy;
        }
    }
    void AddDensity(u32 x, u32 y, f32 amount) noexcept {
        if (x < m_width && y < m_height) m_dens[static_cast<usize>(y) * m_width + x] += amount;
    }
    void Step(f32 dt, u32 jacobi_iters = kDefaultFluidJacobiIters, f32 viscosity = kDefaultFluidViscosity,
              f32 diffusion = kDefaultFluidDiffusion) noexcept;

    [[nodiscard]] u32 Width() const noexcept { return m_width; }
    [[nodiscard]] u32 Height() const noexcept { return m_height; }
    [[nodiscard]] f32 VelX(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_u[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 VelY(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_v[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 Density(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_dens[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 TotalDensity() const noexcept {
        f32 s = 0.0f;
        for (f32 d : m_dens) s += d;
        return s;
    }
    [[nodiscard]] f32 MaxAbsDivergence() const noexcept {
        constexpr u32 kMinDivergenceGridDim = 3u;
        if (m_width < kMinDivergenceGridDim || m_height < kMinDivergenceGridDim) return 0.0f;
        f32 max_div = 0.0f;
        for (u32 y = 1u; y + 1u < m_height; ++y)
            for (u32 x = 1u; x + 1u < m_width; ++x) {
                const usize i = static_cast<usize>(y) * m_width + x;
                max_div = std::max(
                    max_div, std::abs(0.5f * ((m_u[i + 1u] - m_u[i - 1u]) + (m_v[i + m_width] - m_v[i - m_width]))));
            }
        return max_div;
    }

private:
    u32 m_width = 0u;
    u32 m_height = 0u;
    std::vector<f32> m_u;
    std::vector<f32> m_v;
    std::vector<f32> m_u_prev;
    std::vector<f32> m_v_prev;
    std::vector<f32> m_dens;
    std::vector<f32> m_dens_prev;
    std::vector<f32> m_div;
    std::vector<f32> m_pressure;
};

struct SmokeFireParams {
    f32 ambient_temp_k = kDefaultAmbientTempKelvin;
    f32 ignition_temp_k = kDefaultIgnitionTempKelvin;
    f32 fuel_heat_k = kDefaultFuelHeatKelvin;
    f32 buoyancy_alpha = kDefaultSmokeBuoyancyAlpha;
    f32 buoyancy_beta = kDefaultSmokeBuoyancyBeta;
    f32 vorticity_eps = kDefaultVorticityEps;
    f32 burn_rate = kDefaultBurnRate;
    f32 cooling_rate = kDefaultCoolingRate;
    f32 soot_production = kDefaultSootProduction;
    f32 emission_gain = 1.0f;
    u32 jacobi_iters = kDefaultFluidJacobiIters;
};

// Smoke and fire simulation with temperature, fuel, soot, thermal buoyancy,
// vorticity confinement, incompressible projection, and HDR blackbody emission.
class SmokeFireSim {
public:
    SmokeFireSim() = default;

    void Resize(u32 width, u32 height) {
        m_width = width;
        m_height = height;
        const usize n = static_cast<usize>(width) * static_cast<usize>(height);
        for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_fuel, &m_fuel_prev, &m_soot, &m_soot_prev, &m_curl, &m_div,
                        &m_pressure})
            v->assign(n, 0.0f);
        m_temp.assign(n, kDefaultAmbientTempKelvin);
        m_temp_prev.assign(n, kDefaultAmbientTempKelvin);
        m_hdr_emission.assign(n, Vec3{0.0f});
    }
    void Clear() noexcept {
        for (auto* v : {&m_u, &m_v, &m_fuel, &m_soot, &m_curl}) std::ranges::fill(*v, 0.0f);
        std::ranges::fill(m_temp, kDefaultAmbientTempKelvin);
        std::ranges::fill(m_hdr_emission, Vec3{0.0f});
    }

    void InjectSource(u32 x, u32 y, f32 fuel, f32 temp_k, f32 soot = 0.0f) noexcept {
        if (x >= m_width || y >= m_height) return;
        const usize i = static_cast<usize>(y) * m_width + x;
        m_fuel[i] += std::max(0.0f, fuel);
        m_temp[i] = std::max(m_temp[i], temp_k);
        m_soot[i] += std::max(0.0f, soot);
    }
    void Step(f32 dt, const SmokeFireParams& params = {}) noexcept;

    [[nodiscard]] u32 Width() const noexcept { return m_width; }
    [[nodiscard]] u32 Height() const noexcept { return m_height; }
    [[nodiscard]] f32 Temperature(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_temp[static_cast<usize>(y) * m_width + x] : kDefaultAmbientTempKelvin;
    }
    [[nodiscard]] f32 Fuel(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_fuel[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 Soot(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_soot[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 VelX(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_u[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] f32 VelY(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_v[static_cast<usize>(y) * m_width + x] : 0.0f;
    }
    [[nodiscard]] Vec3 HdrEmission(u32 x, u32 y) const noexcept {
        return (x < m_width && y < m_height) ? m_hdr_emission[static_cast<usize>(y) * m_width + x] : Vec3{0.0f};
    }
    [[nodiscard]] Span<const Vec3> HdrEmissionBuffer() const noexcept { return m_hdr_emission; }
    [[nodiscard]] f32 PeakEmissionLuminance() const noexcept {
        f32 peak = 0.0f;
        for (const Vec3& c : m_hdr_emission)
            peak = std::max(peak, kLumaWeightR * c.x + kLumaWeightG * c.y + kLumaWeightB * c.z);
        return peak;
    }
    [[nodiscard]] f32 MeanTemperatureYWeighted() const noexcept;
    [[nodiscard]] f32 TotalSoot() const noexcept {
        f32 s = 0.0f;
        for (f32 v : m_soot) s += v;
        return s;
    }

private:
    void ApplyCombustionAndBuoyancy(f32 dt, const SmokeFireParams& params) noexcept;
    void ApplyVorticityConfinement(f32 dt, f32 eps) noexcept;
    void UpdateBlackbodyEmission(const SmokeFireParams& params) noexcept {
        for (usize i = 0u; i < m_hdr_emission.size(); ++i) {
            m_hdr_emission[i] = BlackbodyKelvinToLinearRgb(m_temp[i], params.emission_gain);
        }
    }

    u32 m_width = 0u;
    u32 m_height = 0u;
    std::vector<f32> m_u;
    std::vector<f32> m_v;
    std::vector<f32> m_u_prev;
    std::vector<f32> m_v_prev;
    std::vector<f32> m_temp;
    std::vector<f32> m_temp_prev;
    std::vector<f32> m_fuel;
    std::vector<f32> m_fuel_prev;
    std::vector<f32> m_soot;
    std::vector<f32> m_soot_prev;
    std::vector<f32> m_curl;
    std::vector<f32> m_div;
    std::vector<f32> m_pressure;
    std::vector<Vec3> m_hdr_emission;
};

} // namespace client
