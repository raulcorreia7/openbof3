#include <engine/client/fluid_sim.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kMaxShallowStability = 0.45f;
constexpr f32 kLaplacianCenter = 4.0f;
constexpr f32 kMinDt = 1e-4f;
constexpr f32 kFoamSpeedScale = 0.1f;
constexpr f32 kPressureWeight = 0.25f;
constexpr f32 kCurlEps = 1e-4f;
constexpr f32 kGridHalf = 0.5f;
constexpr f32 kGridEdge = 1.5f;
constexpr u32 kMinGrid = 3u;

[[nodiscard]] usize CellIdx(u32 x, u32 y, u32 w) noexcept {
    return static_cast<usize>(y) * static_cast<usize>(w) + static_cast<usize>(x);
}

void ApplyBoundary(u32 w, u32 h, std::vector<f32>& f, f32 sign) noexcept {
    if (w < kMinGrid || h < kMinGrid) return;
    for (u32 x = 1u; x + 1u < w; ++x) {
        f[CellIdx(x, 0u, w)] = sign * f[CellIdx(x, 1u, w)];
        f[CellIdx(x, h - 1u, w)] = sign * f[CellIdx(x, h - 2u, w)];
    }
    for (u32 y = 1u; y + 1u < h; ++y) {
        f[CellIdx(0u, y, w)] = sign * f[CellIdx(1u, y, w)];
        f[CellIdx(w - 1u, y, w)] = sign * f[CellIdx(w - 2u, y, w)];
    }
}

void DiffuseField(u32 w, u32 h, std::vector<f32>& dst, const std::vector<f32>& src, f32 diff, f32 dt,
                  u32 iters) noexcept {
    if (!(diff > 0.0f)) {
        dst = src;
        return;
    }
    const f32 a = dt * diff * static_cast<f32>((w - 2u) * (h - 2u));
    const f32 denom = 1.0f + kLaplacianCenter * a;
    for (u32 it = 0u; it < iters; ++it) {
        for (u32 y = 1u; y + 1u < h; ++y) {
            for (u32 x = 1u; x + 1u < w; ++x) {
                const usize i = CellIdx(x, y, w);
                const f32 sum = dst[i - 1u] + dst[i + 1u] + dst[i - w] + dst[i + w];
                dst[i] = (src[i] + a * sum) / denom;
            }
        }
        ApplyBoundary(w, h, dst, 1.0f);
    }
}

void AdvectField(u32 w, u32 h, std::vector<f32>& dst, const std::vector<f32>& src, const std::vector<f32>& u,
                 const std::vector<f32>& v, f32 dt, f32 sign) noexcept {
    if (w < kMinGrid || h < kMinGrid) return;
    const f32 max_x = static_cast<f32>(w) - kGridEdge;
    const f32 max_y = static_cast<f32>(h) - kGridEdge;
    for (u32 y = 1u; y + 1u < h; ++y) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize i = CellIdx(x, y, w);
            const f32 px = std::clamp(static_cast<f32>(x) - dt * u[i], kGridHalf, max_x);
            const f32 py = std::clamp(static_cast<f32>(y) - dt * v[i], kGridHalf, max_y);
            const auto x0 = static_cast<u32>(px);
            const auto y0 = static_cast<u32>(py);
            const f32 sx = px - static_cast<f32>(x0);
            const f32 sy = py - static_cast<f32>(y0);
            const usize b = CellIdx(x0, y0, w);
            const f32 top = src[b] * (1.0f - sx) + src[b + 1u] * sx;
            const f32 bot = src[b + w] * (1.0f - sx) + src[b + w + 1u] * sx;
            dst[i] = top * (1.0f - sy) + bot * sy;
        }
    }
    ApplyBoundary(w, h, dst, sign);
}

void ProjectVelocity(u32 w, u32 h, std::vector<f32>& u, std::vector<f32>& v, std::vector<f32>& div, std::vector<f32>& p,
                     u32 iters) noexcept {
    if (w < kMinGrid || h < kMinGrid) return;
    for (u32 y = 1u; y + 1u < h; ++y)
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize i = CellIdx(x, y, w);
            div[i] = -0.5f * ((u[i + 1u] - u[i - 1u]) + (v[i + w] - v[i - w]));
            p[i] = 0.0f;
        }
    ApplyBoundary(w, h, div, 1.0f);
    ApplyBoundary(w, h, p, 1.0f);
    for (u32 it = 0u; it < iters; ++it) {
        for (u32 y = 1u; y + 1u < h; ++y)
            for (u32 x = 1u; x + 1u < w; ++x) {
                const usize i = CellIdx(x, y, w);
                p[i] = (div[i] + p[i - 1u] + p[i + 1u] + p[i - w] + p[i + w]) * kPressureWeight;
            }
        ApplyBoundary(w, h, p, 1.0f);
    }
    for (u32 y = 1u; y + 1u < h; ++y)
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize i = CellIdx(x, y, w);
            u[i] -= 0.5f * (p[i + 1u] - p[i - 1u]);
            v[i] -= 0.5f * (p[i + w] - p[i - w]);
        }
    ApplyBoundary(w, h, u, -1.0f);
    ApplyBoundary(w, h, v, -1.0f);
}

} // namespace

Vec3 BlackbodyKelvinToLinearRgb(f32 kelvin, f32 intensity) noexcept {
    constexpr f32 kScale = 0.01f;
    constexpr f32 kSplit = 66.0f;
    constexpr f32 kBlueZero = 19.0f;
    constexpr f32 kS60 = 60.0f;
    constexpr f32 kS10 = 10.0f;
    constexpr f32 kGamma = 2.2f;
    constexpr f32 kFloorK = 600.0f;
    constexpr f32 kRefK = 1800.0f;
    constexpr f32 kMaxRad = 36.0f;
    constexpr f32 kRC = 1.292936f;
    constexpr f32 kRE = -0.133205f;
    constexpr f32 kGLC = 0.390081f;
    constexpr f32 kGLB = 0.631841f;
    constexpr f32 kGHC = 1.129891f;
    constexpr f32 kGHE = -0.075515f;
    constexpr f32 kBC = 0.543207f;
    constexpr f32 kBB = 1.196254f;
    if (!std::isfinite(kelvin) || !std::isfinite(intensity) || intensity <= 0.0f) return Vec3{0.0f};
    const f32 t = std::clamp(kelvin, kMinBlackbodyKelvin, kMaxBlackbodyKelvin) * kScale;
    const f32 r = t <= kSplit ? 1.0f : std::clamp(kRC * std::pow(t - kS60, kRE), 0.0f, 1.0f);
    const f32 g = t <= kSplit ? std::clamp(kGLC * std::log(t) - kGLB, 0.0f, 1.0f)
                              : std::clamp(kGHC * std::pow(t - kS60, kGHE), 0.0f, 1.0f);
    f32 b = 1.0f;
    if (t < kSplit) b = t <= kBlueZero ? 0.0f : std::clamp(kBC * std::log(t - kS10) - kBB, 0.0f, 1.0f);
    const Vec3 lin{std::pow(r, kGamma), std::pow(g, kGamma), std::pow(b, kGamma)};
    const f32 nt = std::clamp((kelvin - kFloorK) / kRefK, 0.0f, kMaxBlackbodyKelvin);
    return lin * (std::min(nt * nt, kMaxRad) * intensity);
}

void ShallowWaterSim::Resize(u32 width, u32 height, f32 cell_size) {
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

void ShallowWaterSim::Clear() noexcept {
    std::ranges::fill(m_prev, 0.0f);
    std::ranges::fill(m_curr, 0.0f);
    std::ranges::fill(m_next, 0.0f);
    std::ranges::fill(m_normals, Vec3{0.0f, 1.0f, 0.0f});
    std::ranges::fill(m_foam, 0.0f);
}

f32 ShallowWaterSim::TotalVolume() const noexcept {
    f32 s = 0.0f;
    for (f32 h : m_curr) s += h;
    return s;
}

f32 ShallowWaterSim::PeakAbsHeight() const noexcept {
    f32 p = 0.0f;
    for (f32 h : m_curr) p = std::max(p, std::abs(h));
    return p;
}

void ShallowWaterSim::AddImpulse(u32 cx, u32 cy, f32 strength, u32 radius) noexcept {
    if (m_width == 0u || m_height == 0u || !std::isfinite(strength)) return;
    const f32 rad = static_cast<f32>(std::max(1u, radius));
    const u32 x0 = cx > radius ? cx - radius : 0u;
    const u32 x1 = std::min(m_width - 1u, cx + radius);
    const u32 y0 = cy > radius ? cy - radius : 0u;
    const u32 y1 = std::min(m_height - 1u, cy + radius);
    for (u32 y = y0; y <= y1; ++y) {
        for (u32 x = x0; x <= x1; ++x) {
            const f32 dx = static_cast<f32>(static_cast<i32>(x) - static_cast<i32>(cx));
            const f32 dy = static_cast<f32>(static_cast<i32>(y) - static_cast<i32>(cy));
            const f32 dist = std::sqrt(dx * dx + dy * dy);
            if (dist <= rad) {
                const f32 delta = strength * (1.0f - dist / (rad + 1.0f));
                const usize i = CellIdx(x, y, m_width);
                m_curr[i] += delta;
                m_prev[i] += delta;
            }
        }
    }
}

void ShallowWaterSim::Step(f32 dt, f32 wave_speed, f32 damping) noexcept {
    if (m_width < kMinGrid || m_height < kMinGrid || !(dt > 0.0f) || !std::isfinite(dt)) return;
    const f32 inv_dx = 1.0f / m_cell_size;
    const f32 c2 = std::clamp(wave_speed * wave_speed * dt * dt * inv_dx * inv_dx, 0.0f, kMaxShallowStability);
    const f32 damp = std::clamp(damping, 0.0f, 1.0f);
    for (u32 y = 0u; y < m_height; ++y) {
        const u32 yd = y > 0u ? y - 1u : y;
        const u32 yu = y + 1u < m_height ? y + 1u : y;
        for (u32 x = 0u; x < m_width; ++x) {
            const u32 xl = x > 0u ? x - 1u : x;
            const u32 xr = x + 1u < m_width ? x + 1u : x;
            const usize i = CellIdx(x, y, m_width);
            const f32 hc = m_curr[i];
            const f32 lap = (m_curr[CellIdx(xl, y, m_width)] + m_curr[CellIdx(xr, y, m_width)] +
                             m_curr[CellIdx(x, yd, m_width)] + m_curr[CellIdx(x, yu, m_width)]) -
                            kLaplacianCenter * hc;
            m_next[i] = ((2.0f * hc - m_prev[i]) + c2 * lap) * damp;
        }
    }
    m_prev.swap(m_curr);
    m_curr.swap(m_next);
    RecomputeNormalsAndFoam(dt);
}

void ShallowWaterSim::RecomputeNormalsAndFoam(f32 dt) noexcept {
    const f32 inv_dx = 1.0f / m_cell_size;
    const f32 inv_dt = 1.0f / std::max(dt, kMinDt);
    for (u32 y = 0u; y < m_height; ++y) {
        const u32 yd = y > 0u ? y - 1u : y;
        const u32 yu = y + 1u < m_height ? y + 1u : y;
        for (u32 x = 0u; x < m_width; ++x) {
            const u32 xl = x > 0u ? x - 1u : x;
            const u32 xr = x + 1u < m_width ? x + 1u : x;
            const usize i = CellIdx(x, y, m_width);
            const f32 dhdx = (m_curr[CellIdx(xr, y, m_width)] - m_curr[CellIdx(xl, y, m_width)]) * 0.5f * inv_dx;
            const f32 dhdz = (m_curr[CellIdx(x, yu, m_width)] - m_curr[CellIdx(x, yd, m_width)]) * 0.5f * inv_dx;
            m_normals[i] = math::SafeNormalize(Vec3{-dhdx, 1.0f, -dhdz}, Vec3{0.0f, 1.0f, 0.0f});
            const f32 speed = std::abs(m_curr[i] - m_prev[i]) * inv_dt;
            m_foam[i] = std::clamp(std::sqrt(dhdx * dhdx + dhdz * dhdz) + speed * kFoamSpeedScale -
                                       kDefaultShallowFoamThreshold,
                                   0.0f, 1.0f);
        }
    }
}

void EulerianFluidSim::Resize(u32 width, u32 height) {
    m_width = width;
    m_height = height;
    const usize n = static_cast<usize>(width) * static_cast<usize>(height);
    for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_dens, &m_dens_prev, &m_div, &m_pressure}) {
        v->assign(n, 0.0f);
    }
}

void EulerianFluidSim::Clear() noexcept {
    for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_dens, &m_dens_prev, &m_div, &m_pressure}) {
        std::ranges::fill(*v, 0.0f);
    }
}

void EulerianFluidSim::AddForce(u32 x, u32 y, f32 fx, f32 fy) noexcept {
    if (x < m_width && y < m_height) {
        const usize i = CellIdx(x, y, m_width);
        m_u[i] += fx;
        m_v[i] += fy;
    }
}

void EulerianFluidSim::AddDensity(u32 x, u32 y, f32 amount) noexcept {
    if (x < m_width && y < m_height) m_dens[CellIdx(x, y, m_width)] += amount;
}

f32 EulerianFluidSim::TotalDensity() const noexcept {
    f32 s = 0.0f;
    for (f32 d : m_dens) s += d;
    return s;
}

f32 EulerianFluidSim::MaxAbsDivergence() const noexcept {
    if (m_width < kMinGrid || m_height < kMinGrid) return 0.0f;
    f32 max_div = 0.0f;
    for (u32 y = 1u; y + 1u < m_height; ++y) {
        for (u32 x = 1u; x + 1u < m_width; ++x) {
            const usize i = CellIdx(x, y, m_width);
            max_div = std::max(max_div,
                               std::abs(0.5f * ((m_u[i + 1u] - m_u[i - 1u]) + (m_v[i + m_width] - m_v[i - m_width]))));
        }
    }
    return max_div;
}

void EulerianFluidSim::Step(f32 dt, u32 jacobi_iters, f32 viscosity, f32 diffusion) noexcept {
    if (m_width < kMinGrid || m_height < kMinGrid || !(dt > 0.0f) || !std::isfinite(dt)) return;
    DiffuseField(m_width, m_height, m_u_prev, m_u, viscosity, dt, jacobi_iters);
    DiffuseField(m_width, m_height, m_v_prev, m_v, viscosity, dt, jacobi_iters);
    ProjectVelocity(m_width, m_height, m_u_prev, m_v_prev, m_div, m_pressure, jacobi_iters);
    AdvectField(m_width, m_height, m_u, m_u_prev, m_u_prev, m_v_prev, dt, -1.0f);
    AdvectField(m_width, m_height, m_v, m_v_prev, m_u_prev, m_v_prev, dt, -1.0f);
    ProjectVelocity(m_width, m_height, m_u, m_v, m_div, m_pressure, jacobi_iters);
    DiffuseField(m_width, m_height, m_dens_prev, m_dens, diffusion, dt, jacobi_iters);
    AdvectField(m_width, m_height, m_dens, m_dens_prev, m_u, m_v, dt, 1.0f);
}

void SmokeFireSim::Resize(u32 width, u32 height) {
    m_width = width;
    m_height = height;
    const usize n = static_cast<usize>(width) * static_cast<usize>(height);
    for (auto* v : {&m_u, &m_v, &m_u_prev, &m_v_prev, &m_fuel, &m_fuel_prev, &m_soot, &m_soot_prev, &m_curl, &m_div,
                    &m_pressure}) {
        v->assign(n, 0.0f);
    }
    m_temp.assign(n, kDefaultAmbientTempKelvin);
    m_temp_prev.assign(n, kDefaultAmbientTempKelvin);
    m_hdr_emission.assign(n, Vec3{0.0f});
}

void SmokeFireSim::Clear() noexcept {
    for (auto* v : {&m_u, &m_v, &m_fuel, &m_soot, &m_curl}) std::ranges::fill(*v, 0.0f);
    std::ranges::fill(m_temp, kDefaultAmbientTempKelvin);
    std::ranges::fill(m_hdr_emission, Vec3{0.0f});
}

void SmokeFireSim::InjectSource(u32 x, u32 y, f32 fuel, f32 temp_k, f32 soot) noexcept {
    if (x >= m_width || y >= m_height) return;
    const usize i = CellIdx(x, y, m_width);
    m_fuel[i] += std::max(0.0f, fuel);
    m_temp[i] = std::max(m_temp[i], temp_k);
    m_soot[i] += std::max(0.0f, soot);
}

f32 SmokeFireSim::PeakEmissionLuminance() const noexcept {
    f32 peak = 0.0f;
    for (const Vec3& c : m_hdr_emission) {
        peak = std::max(peak, kLumaWeightR * c.x + kLumaWeightG * c.y + kLumaWeightB * c.z);
    }
    return peak;
}

f32 SmokeFireSim::TotalSoot() const noexcept {
    f32 s = 0.0f;
    for (f32 v : m_soot) s += v;
    return s;
}

void SmokeFireSim::UpdateBlackbodyEmission(const SmokeFireParams& params) noexcept {
    for (usize i = 0u; i < m_hdr_emission.size(); ++i) {
        m_hdr_emission[i] = BlackbodyKelvinToLinearRgb(m_temp[i], params.emission_gain);
    }
}

void SmokeFireSim::ApplyCombustionAndBuoyancy(f32 dt, const SmokeFireParams& params) noexcept {
    const f32 cool = std::exp(-std::max(0.0f, params.cooling_rate) * dt);
    for (u32 y = 1u; y + 1u < m_height; ++y) {
        for (u32 x = 1u; x + 1u < m_width; ++x) {
            const usize i = CellIdx(x, y, m_width);
            if (m_fuel[i] > 0.0f && m_temp[i] >= params.ignition_temp_k) {
                const f32 burned = std::min(m_fuel[i], params.burn_rate * dt);
                m_fuel[i] -= burned;
                m_temp[i] += burned * params.fuel_heat_k;
                m_soot[i] += burned * params.soot_production;
            }
            m_v[i] +=
                ((m_temp[i] - params.ambient_temp_k) * params.buoyancy_alpha - m_soot[i] * params.buoyancy_beta) * dt;
            m_temp[i] = params.ambient_temp_k + (m_temp[i] - params.ambient_temp_k) * cool;
        }
    }
}

void SmokeFireSim::ApplyVorticityConfinement(f32 dt, f32 eps) noexcept {
    if (eps <= 0.0f) return;
    const u32 w = m_width;
    for (u32 y = 1u; y + 1u < m_height; ++y) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize i = CellIdx(x, y, w);
            m_curl[i] = 0.5f * ((m_v[i + 1u] - m_v[i - 1u]) - (m_u[i + w] - m_u[i - w]));
        }
    }
    for (u32 y = 1u; y + 1u < m_height; ++y) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize i = CellIdx(x, y, w);
            const f32 gx = std::abs(m_curl[i + 1u]) - std::abs(m_curl[i - 1u]);
            const f32 gy = std::abs(m_curl[i + w]) - std::abs(m_curl[i - w]);
            const f32 len = std::sqrt(gx * gx + gy * gy);
            if (len > kCurlEps) {
                m_u[i] += eps * ((gy / len) * m_curl[i]) * dt;
                m_v[i] += eps * (-(gx / len) * m_curl[i]) * dt;
            }
        }
    }
}

void SmokeFireSim::Step(f32 dt, const SmokeFireParams& params) noexcept {
    if (m_width < kMinGrid || m_height < kMinGrid || !(dt > 0.0f) || !std::isfinite(dt)) return;
    ApplyCombustionAndBuoyancy(dt, params);
    ApplyVorticityConfinement(dt, params.vorticity_eps);
    ProjectVelocity(m_width, m_height, m_u, m_v, m_div, m_pressure, params.jacobi_iters);
    m_u_prev.swap(m_u);
    m_v_prev.swap(m_v);
    AdvectField(m_width, m_height, m_u, m_u_prev, m_u_prev, m_v_prev, dt, -1.0f);
    AdvectField(m_width, m_height, m_v, m_v_prev, m_u_prev, m_v_prev, dt, -1.0f);
    ProjectVelocity(m_width, m_height, m_u, m_v, m_div, m_pressure, params.jacobi_iters);
    m_temp_prev.swap(m_temp);
    m_fuel_prev.swap(m_fuel);
    m_soot_prev.swap(m_soot);
    AdvectField(m_width, m_height, m_temp, m_temp_prev, m_u, m_v, dt, 1.0f);
    AdvectField(m_width, m_height, m_fuel, m_fuel_prev, m_u, m_v, dt, 1.0f);
    AdvectField(m_width, m_height, m_soot, m_soot_prev, m_u, m_v, dt, 1.0f);
    UpdateBlackbodyEmission(params);
}

f32 SmokeFireSim::MeanTemperatureYWeighted() const noexcept {
    f32 sum_w = 0.0f;
    f32 sum_wy = 0.0f;
    for (u32 y = 0u; y < m_height; ++y) {
        for (u32 x = 0u; x < m_width; ++x) {
            const f32 excess = std::max(0.0f, m_temp[CellIdx(x, y, m_width)] - kDefaultAmbientTempKelvin);
            sum_w += excess;
            sum_wy += excess * static_cast<f32>(y);
        }
    }
    return sum_w > 0.0f ? sum_wy / sum_w : 0.0f;
}

} // namespace client
