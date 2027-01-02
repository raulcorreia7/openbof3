#include <engine/vfx/fluids.hpp>

#include <algorithm>
#include <cmath>

namespace vfx {
namespace {

[[nodiscard]] f32 SafeFinite(f32 v) noexcept {
    return std::isfinite(v) ? v : 0.0f;
}

[[nodiscard]] f32 StreamPotential(f32 x, f32 z, f32 t) noexcept {
    return std::sin(x * 0.43f + t * 0.37f) * std::cos(z * 0.39f - t * 0.29f) +
           0.5f * std::sin((x + z) * 0.71f - t * 0.51f);
}

} // namespace

void WorldField::Init(const FluidGridDesc& desc) noexcept {
    m_desc = desc;
    m_desc.depth_slices = 1u;
    m_desc.cell_size_m = std::max(m_desc.cell_size_m, 0.05f);
    const usize cells = static_cast<usize>(m_desc.width) * static_cast<usize>(m_desc.height);
    m_active = cells > 0u;
    m_vx.assign(cells, 0.0f);
    m_vz.assign(cells, 0.0f);
    m_vx_tmp.assign(cells, 0.0f);
    m_vz_tmp.assign(cells, 0.0f);
    m_pressure.assign(cells, 0.0f);
    m_divergence.assign(cells, 0.0f);
    m_ripple_curr.assign(cells, 0.0f);
    m_ripple_prev.assign(cells, 0.0f);
    m_export_vx.assign(cells, 0.0f);
    m_export_vz.assign(cells, 0.0f);
    m_obstacle_sdf.assign(cells, 255u);
    m_motor_count = 0u;
    m_dipole_count = 0u;
    m_ripple_count = 0u;
}

void WorldField::InitForPreset(QualityPreset preset, HardwareTier tier) noexcept {
    if (preset == QualityPreset::Vanilla || preset == QualityPreset::Classic) {
        *this = WorldField{};
        return;
    }
    const u16 dim = (preset == QualityPreset::Diorama && tier == HardwareTier::TierA) ? kWorldFieldDimDiorama
                                                                                      : kWorldFieldDimModern;
    Init(FluidGridDesc{
        .width = dim,
        .height = dim,
        .depth_slices = 1u,
        .diffuse_iters = 5u,
        .project_iters = 10u,
        .cell_size_m = kDefaultCellSizeM,
        .damping = 1.6f,
        .max_speed_mps = kDefaultMaxSpeedMps,
        .curl_amp = 0.4f,
        .ripple_c = 1.2f,
        .ripple_damp = 1.8f,
    });
}

void WorldField::Clear() noexcept {
    std::fill(m_vx.begin(), m_vx.end(), 0.0f);
    std::fill(m_vz.begin(), m_vz.end(), 0.0f);
    std::fill(m_vx_tmp.begin(), m_vx_tmp.end(), 0.0f);
    std::fill(m_vz_tmp.begin(), m_vz_tmp.end(), 0.0f);
    std::fill(m_pressure.begin(), m_pressure.end(), 0.0f);
    std::fill(m_divergence.begin(), m_divergence.end(), 0.0f);
    std::fill(m_ripple_curr.begin(), m_ripple_curr.end(), 0.0f);
    std::fill(m_ripple_prev.begin(), m_ripple_prev.end(), 0.0f);
    std::fill(m_export_vx.begin(), m_export_vx.end(), 0.0f);
    std::fill(m_export_vz.begin(), m_export_vz.end(), 0.0f);
    m_motor_count = 0u;
    m_dipole_count = 0u;
    m_ripple_count = 0u;
}

void WorldField::ResetEpoch() noexcept {
    ++m_epoch;
    Clear();
}

void WorldField::SetOrigin(f32 center_x, f32 center_z) noexcept {
    if (!m_active) return;
    const f32 half_w = 0.5f * static_cast<f32>(m_desc.width) * m_desc.cell_size_m;
    const f32 half_h = 0.5f * static_cast<f32>(m_desc.height) * m_desc.cell_size_m;
    const i32 next_x = static_cast<i32>(std::floor((center_x - half_w) / m_desc.cell_size_m));
    const i32 next_z = static_cast<i32>(std::floor((center_z - half_h) / m_desc.cell_size_m));
    const i32 sx = next_x - m_origin_cell_x;
    const i32 sz = next_z - m_origin_cell_z;
    if (sx != 0 || sz != 0) RebaseScroll(sx, sz);
    m_origin_cell_x = next_x;
    m_origin_cell_z = next_z;
}

void WorldField::RebaseScroll(i32 shift_x, i32 shift_z) noexcept {
    const i32 w = static_cast<i32>(m_desc.width);
    const i32 h = static_cast<i32>(m_desc.height);
    if (std::abs(shift_x) >= w || std::abs(shift_z) >= h) {
        Clear();
        return;
    }
    std::fill(m_vx_tmp.begin(), m_vx_tmp.end(), 0.0f);
    std::fill(m_vz_tmp.begin(), m_vz_tmp.end(), 0.0f);
    for (i32 z = 0; z < h; ++z) {
        const i32 src_z = z + shift_z;
        if (src_z < 0 || src_z >= h) continue;
        for (i32 x = 0; x < w; ++x) {
            const i32 src_x = x + shift_x;
            if (src_x < 0 || src_x >= w) continue;
            const usize dst = Idx(static_cast<u32>(x), static_cast<u32>(z));
            const usize src = Idx(static_cast<u32>(src_x), static_cast<u32>(src_z));
            m_vx_tmp[dst] = m_vx[src];
            m_vz_tmp[dst] = m_vz[src];
        }
    }
    m_vx.swap(m_vx_tmp);
    m_vz.swap(m_vz_tmp);
}

void WorldField::SetObstacle(u32 gx, u32 gz, u8 sdf_val) noexcept {
    if (gx >= m_desc.width || gz >= m_desc.height) return;
    m_obstacle_sdf[Idx(gx, gz)] = sdf_val;
}

bool WorldField::AddMotor(const FlowMotor& motor) noexcept {
    if (m_motor_count >= m_motors.size()) return false;
    m_motors[m_motor_count++] = motor;
    return true;
}

bool WorldField::AddDipoleWake(const DipoleWake& wake) noexcept {
    if (m_dipole_count >= m_dipoles.size()) return false;
    m_dipoles[m_dipole_count++] = wake;
    return true;
}

bool WorldField::AddRippleImpulse(const RippleImpulse& impulse) noexcept {
    if (m_ripple_count >= m_ripples.size()) return false;
    m_ripples[m_ripple_count++] = impulse;
    return true;
}

void WorldField::InjectMotorsAndDipoles(f32 dt_sec) noexcept {
    const f32 inv_cell = 1.0f / m_desc.cell_size_m;
    const f32 ox = static_cast<f32>(m_origin_cell_x) * m_desc.cell_size_m;
    const f32 oz = static_cast<f32>(m_origin_cell_z) * m_desc.cell_size_m;
    const i32 w = static_cast<i32>(m_desc.width);
    const i32 h = static_cast<i32>(m_desc.height);

    for (usize i = 0u; i < m_motor_count; ++i) {
        const auto& m = m_motors[i];
        if (!m.active) continue;
        const f32 r = std::max(m.radius, m_desc.cell_size_m);
        const i32 x0 = std::max(0, static_cast<i32>((m.pos.x - r - ox) * inv_cell));
        const i32 x1 = std::min(w - 1, static_cast<i32>((m.pos.x + r - ox) * inv_cell));
        const i32 z0 = std::max(0, static_cast<i32>((m.pos.z - r - oz) * inv_cell));
        const i32 z1 = std::min(h - 1, static_cast<i32>((m.pos.z + r - oz) * inv_cell));
        for (i32 gz = z0; gz <= z1; ++gz) {
            const f32 wz = oz + (static_cast<f32>(gz) + 0.5f) * m_desc.cell_size_m;
            for (i32 gx = x0; gx <= x1; ++gx) {
                const f32 wx = ox + (static_cast<f32>(gx) + 0.5f) * m_desc.cell_size_m;
                const f32 dx = wx - m.pos.x;
                const f32 dz = wz - m.pos.z;
                const f32 dist = std::sqrt(dx * dx + dz * dz);
                if (dist > r) continue;
                const f32 fall = (1.0f - dist / r) * m.strength * dt_sec;
                const usize k = Idx(static_cast<u32>(gx), static_cast<u32>(gz));
                if (m_obstacle_sdf[k] == 0u) continue;
                if (m.kind == ForceKind::RadialBlast || m.kind == ForceKind::Footstep) {
                    const f32 inv_d = 1.0f / std::max(dist, 0.05f);
                    m_vx[k] += dx * inv_d * fall;
                    m_vz[k] += dz * inv_d * fall;
                } else if (m.kind == ForceKind::Vortex) {
                    const f32 inv_d = 1.0f / std::max(dist, 0.05f);
                    m_vx[k] += -dz * inv_d * fall;
                    m_vz[k] += dx * inv_d * fall;
                } else {
                    m_vx[k] += m.dir.x * fall;
                    m_vz[k] += m.dir.z * fall;
                }
            }
        }
    }

    for (usize i = 0u; i < m_dipole_count; ++i) {
        const auto& d = m_dipoles[i];
        if (!d.active) continue;
        const f32 r_body = std::max(d.radius, m_desc.cell_size_m);
        const f32 r_max = r_body * 3.0f;
        const i32 x0 = std::max(0, static_cast<i32>((d.x - r_max - ox) * inv_cell));
        const i32 x1 = std::min(w - 1, static_cast<i32>((d.x + r_max - ox) * inv_cell));
        const i32 z0 = std::max(0, static_cast<i32>((d.z - r_max - oz) * inv_cell));
        const i32 z1 = std::min(h - 1, static_cast<i32>((d.z + r_max - oz) * inv_cell));
        for (i32 gz = z0; gz <= z1; ++gz) {
            const f32 wz = oz + (static_cast<f32>(gz) + 0.5f) * m_desc.cell_size_m;
            for (i32 gx = x0; gx <= x1; ++gx) {
                const f32 wx = ox + (static_cast<f32>(gx) + 0.5f) * m_desc.cell_size_m;
                const f32 rx = wx - d.x;
                const f32 rz = wz - d.z;
                const f32 r2 = std::max(rx * rx + rz * rz, r_body * r_body * 0.25f);
                const f32 dist = std::sqrt(r2);
                if (dist > r_max) continue;
                const f32 u = std::clamp((r_max - dist) / r_body, 0.0f, 1.0f);
                const f32 blend = u * u * (3.0f - 2.0f * u);
                const f32 dipole = (r_body * r_body) / r2;
                const usize k = Idx(static_cast<u32>(gx), static_cast<u32>(gz));
                m_vx[k] += d.vx * dipole * blend * 0.25f;
                m_vz[k] += d.vz * dipole * blend * 0.25f;
            }
        }
    }
}

void WorldField::DiffuseVelocity(f32 dt_sec) noexcept {
    const u32 w = m_desc.width;
    const u32 h = m_desc.height;
    const f32 a = dt_sec * 0.25f;
    const f32 inv = 1.0f / (1.0f + 4.0f * a);
    for (u16 it = 0u; it < m_desc.diffuse_iters; ++it) {
        for (u32 z = 1u; z + 1u < h; ++z) {
            for (u32 x = 1u; x + 1u < w; ++x) {
                const usize k = Idx(x, z);
                if (m_obstacle_sdf[k] == 0u) {
                    m_vx_tmp[k] = 0.0f;
                    m_vz_tmp[k] = 0.0f;
                    continue;
                }
                m_vx_tmp[k] = (m_vx[k] + a * (m_vx[k - 1u] + m_vx[k + 1u] + m_vx[k - w] + m_vx[k + w])) * inv;
                m_vz_tmp[k] = (m_vz[k] + a * (m_vz[k - 1u] + m_vz[k + 1u] + m_vz[k - w] + m_vz[k + w])) * inv;
            }
        }
        m_vx.swap(m_vx_tmp);
        m_vz.swap(m_vz_tmp);
    }
}

void WorldField::ProjectPressure(u16 iters) noexcept {
    const u32 w = m_desc.width;
    const u32 h = m_desc.height;
    const f32 ch = m_desc.cell_size_m;
    for (u32 z = 1u; z + 1u < h; ++z) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize k = Idx(x, z);
            m_divergence[k] = -0.5f * ch * (m_vx[k + 1u] - m_vx[k - 1u] + m_vz[k + w] - m_vz[k - w]);
            m_pressure[k] = 0.0f;
        }
    }
    for (u16 it = 0u; it < iters; ++it) {
        for (u32 z = 1u; z + 1u < h; ++z) {
            for (u32 x = 1u; x + 1u < w; ++x) {
                const usize k = Idx(x, z);
                m_vx_tmp[k] = 0.25f * (m_divergence[k] + m_pressure[k - 1u] + m_pressure[k + 1u] + m_pressure[k - w] +
                                       m_pressure[k + w]);
            }
        }
        for (u32 z = 1u; z + 1u < h; ++z) {
            for (u32 x = 1u; x + 1u < w; ++x) m_pressure[Idx(x, z)] = m_vx_tmp[Idx(x, z)];
        }
    }
    const f32 inv_2ch = 0.5f / ch;
    for (u32 z = 1u; z + 1u < h; ++z) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize k = Idx(x, z);
            if (m_obstacle_sdf[k] == 0u) {
                m_vx[k] = 0.0f;
                m_vz[k] = 0.0f;
                continue;
            }
            m_vx[k] -= inv_2ch * (m_pressure[k + 1u] - m_pressure[k - 1u]);
            m_vz[k] -= inv_2ch * (m_pressure[k + w] - m_pressure[k - w]);
        }
    }
}

void WorldField::AdvectVelocity(f32 dt_sec) noexcept {
    const u32 w = m_desc.width;
    const u32 h = m_desc.height;
    const f32 inv_ch = 1.0f / m_desc.cell_size_m;
    const f32 max_x = static_cast<f32>(w - 2u);
    const f32 max_z = static_cast<f32>(h - 2u);
    for (u32 z = 1u; z + 1u < h; ++z) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize k = Idx(x, z);
            const f32 bx = std::clamp(static_cast<f32>(x) - m_vx[k] * dt_sec * inv_ch, 1.0f, max_x);
            const f32 bz = std::clamp(static_cast<f32>(z) - m_vz[k] * dt_sec * inv_ch, 1.0f, max_z);
            const u32 ix = static_cast<u32>(bx);
            const u32 iz = static_cast<u32>(bz);
            const f32 fx = bx - static_cast<f32>(ix);
            const f32 fz = bz - static_cast<f32>(iz);
            const usize k00 = Idx(ix, iz);
            const usize k10 = k00 + 1u;
            const usize k01 = k00 + w;
            const usize k11 = k01 + 1u;
            m_vx_tmp[k] = (1.0f - fz) * ((1.0f - fx) * m_vx[k00] + fx * m_vx[k10]) +
                          fz * ((1.0f - fx) * m_vx[k01] + fx * m_vx[k11]);
            m_vz_tmp[k] = (1.0f - fz) * ((1.0f - fx) * m_vz[k00] + fx * m_vz[k10]) +
                          fz * ((1.0f - fx) * m_vz[k01] + fx * m_vz[k11]);
        }
    }
    m_vx.swap(m_vx_tmp);
    m_vz.swap(m_vz_tmp);
}

void WorldField::ApplyVorticityAndDrag(f32 dt_sec) noexcept {
    const f32 decay = std::exp(-std::max(m_desc.damping, 0.0f) * dt_sec);
    const f32 cfl_cap = std::min(m_desc.max_speed_mps, m_desc.cell_size_m / std::max(dt_sec, 1.0e-4f));
    for (usize k = 0u; k < m_vx.size(); ++k) {
        f32 vx = SafeFinite(m_vx[k]) * decay;
        f32 vz = SafeFinite(m_vz[k]) * decay;
        const f32 sp = std::sqrt(vx * vx + vz * vz);
        if (sp > cfl_cap && sp > 1.0e-5f) {
            const f32 s = cfl_cap / sp;
            vx *= s;
            vz *= s;
        }
        m_vx[k] = vx;
        m_vz[k] = vz;
        m_export_vx[k] = vx + m_wind_x;
        m_export_vz[k] = vz + m_wind_z;
    }
}

void WorldField::StepRipples(f32 dt_sec) noexcept {
    const u32 w = m_desc.width;
    const u32 h = m_desc.height;
    const f32 ox = static_cast<f32>(m_origin_cell_x) * m_desc.cell_size_m;
    const f32 oz = static_cast<f32>(m_origin_cell_z) * m_desc.cell_size_m;
    const f32 inv_ch = 1.0f / m_desc.cell_size_m;
    for (usize i = 0u; i < m_ripple_count; ++i) {
        const auto& imp = m_ripples[i];
        if (!imp.active) continue;
        const i32 cx = static_cast<i32>((imp.x - ox) * inv_ch);
        const i32 cz = static_cast<i32>((imp.z - oz) * inv_ch);
        if (cx > 0 && cz > 0 && cx < static_cast<i32>(w - 1u) && cz < static_cast<i32>(h - 1u)) {
            m_ripple_curr[Idx(static_cast<u32>(cx), static_cast<u32>(cz))] += std::clamp(imp.strength, -0.5f, 0.5f);
        }
    }
    const f32 cfl = std::min(m_desc.ripple_c * dt_sec / m_desc.cell_size_m, kMaxCflRipple * 0.85f);
    const f32 c2 = cfl * cfl;
    const f32 damp = std::exp(-std::max(m_desc.ripple_damp, 0.1f) * dt_sec);
    const f32 max_slope = 0.5f * m_desc.cell_size_m;
    for (u32 z = 1u; z + 1u < h; ++z) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize k = Idx(x, z);
            const f32 lap = m_ripple_curr[k - 1u] + m_ripple_curr[k + 1u] + m_ripple_curr[k - w] +
                            m_ripple_curr[k + w] - 4.0f * m_ripple_curr[k];
            const f32 next = (2.0f * m_ripple_curr[k] - m_ripple_prev[k] + c2 * lap) * damp;
            m_vx_tmp[k] = std::clamp(SafeFinite(next), -max_slope, max_slope);
        }
    }
    for (u32 z = 1u; z + 1u < h; ++z) {
        for (u32 x = 1u; x + 1u < w; ++x) {
            const usize k = Idx(x, z);
            m_ripple_prev[k] = m_ripple_curr[k];
            m_ripple_curr[k] = m_vx_tmp[k];
        }
    }
    m_ripple_count = 0u;
}

void WorldField::Step(f32 dt_sec, f32 time_sec) noexcept {
    (void)time_sec;
    if (!m_active || !(dt_sec > 0.0f)) return;
    const f32 dt = std::min(dt_sec, 0.05f);
    InjectMotorsAndDipoles(dt);
    DiffuseVelocity(dt);
    ProjectPressure(m_desc.project_iters);
    AdvectVelocity(dt);
    ProjectPressure(m_desc.project_iters);
    ApplyVorticityAndDrag(dt);
    StepRipples(dt);
    m_motor_count = 0u;
    m_dipole_count = 0u;
}

FlowSample WorldField::SampleVelocity(f32 world_x, f32 world_z) const noexcept {
    if (!m_active) return FlowSample{m_wind_x, m_wind_z};
    const f32 ox = static_cast<f32>(m_origin_cell_x) * m_desc.cell_size_m;
    const f32 oz = static_cast<f32>(m_origin_cell_z) * m_desc.cell_size_m;
    const i32 gx = static_cast<i32>((world_x - ox) / m_desc.cell_size_m);
    const i32 gz = static_cast<i32>((world_z - oz) / m_desc.cell_size_m);
    if (gx < 0 || gz < 0 || gx >= static_cast<i32>(m_desc.width) || gz >= static_cast<i32>(m_desc.height)) {
        return FlowSample{m_wind_x, m_wind_z};
    }
    const usize k = Idx(static_cast<u32>(gx), static_cast<u32>(gz));
    return FlowSample{m_vx[k], m_vz[k]};
}

FlowSample WorldField::SampleExportedWind(f32 world_x, f32 world_z) const noexcept {
    if (!m_active) return FlowSample{m_wind_x, m_wind_z};
    const f32 ox = static_cast<f32>(m_origin_cell_x) * m_desc.cell_size_m;
    const f32 oz = static_cast<f32>(m_origin_cell_z) * m_desc.cell_size_m;
    const i32 gx = static_cast<i32>((world_x - ox) / m_desc.cell_size_m);
    const i32 gz = static_cast<i32>((world_z - oz) / m_desc.cell_size_m);
    if (gx < 0 || gz < 0 || gx >= static_cast<i32>(m_desc.width) || gz >= static_cast<i32>(m_desc.height)) {
        return FlowSample{m_wind_x, m_wind_z};
    }
    const usize k = Idx(static_cast<u32>(gx), static_cast<u32>(gz));
    return FlowSample{m_export_vx[k], m_export_vz[k]};
}

f32 WorldField::SampleRippleHeight(f32 world_x, f32 world_z) const noexcept {
    if (!m_active) return 0.0f;
    const f32 ox = static_cast<f32>(m_origin_cell_x) * m_desc.cell_size_m;
    const f32 oz = static_cast<f32>(m_origin_cell_z) * m_desc.cell_size_m;
    const i32 gx = static_cast<i32>((world_x - ox) / m_desc.cell_size_m);
    const i32 gz = static_cast<i32>((world_z - oz) / m_desc.cell_size_m);
    if (gx < 0 || gz < 0 || gx >= static_cast<i32>(m_desc.width) || gz >= static_cast<i32>(m_desc.height)) {
        return 0.0f;
    }
    return m_ripple_curr[Idx(static_cast<u32>(gx), static_cast<u32>(gz))];
}

FlowSample WorldField::EvalBridsonCurl(f32 world_x, f32 world_z, f32 time_sec, f32 obstacle_dist) const noexcept {
    // Modulate the stream potential psi (never velocity) so div(v) == 0 analytically.
    constexpr f32 kEps = 0.01f;
    constexpr f32 kD0 = 1.0f;
    const f32 amp = m_desc.curl_amp > 0.0f ? m_desc.curl_amp : 0.4f;
    const auto psi = [&](f32 x, f32 z) noexcept -> f32 {
        const f32 u = std::clamp(obstacle_dist / kD0, 0.0f, 1.0f);
        return amp * (u * u * (3.0f - 2.0f * u)) * StreamPotential(x, z, time_sec);
    };
    const f32 dpsi_dz = (psi(world_x, world_z + kEps) - psi(world_x, world_z - kEps)) / (2.0f * kEps);
    const f32 dpsi_dx = (psi(world_x + kEps, world_z) - psi(world_x - kEps, world_z)) / (2.0f * kEps);
    return FlowSample{m_wind_x + dpsi_dz, m_wind_z - dpsi_dx};
}

f32 WorldField::ComputeDivergenceRms() const noexcept {
    if (!m_active || m_desc.width < 3u || m_desc.height < 3u) return 0.0f;
    const u32 w = m_desc.width;
    const u32 h = m_desc.height;
    const f32 inv_2ch = 0.5f / m_desc.cell_size_m;
    f64 sum_sq = 0.0;
    usize count = 0u;
    for (u32 z = 2u; z + 2u < h; ++z) {
        for (u32 x = 2u; x + 2u < w; ++x) {
            const usize k = Idx(x, z);
            const f32 d = (m_vx[k + 1u] - m_vx[k - 1u] + m_vz[k + w] - m_vz[k - w]) * inv_2ch;
            sum_sq += static_cast<f64>(d) * static_cast<f64>(d);
            ++count;
        }
    }
    return count > 0u ? static_cast<f32>(std::sqrt(sum_sq / static_cast<f64>(count))) : 0.0f;
}

f32 WorldField::ComputeKineticEnergy() const noexcept {
    f64 energy = 0.0;
    for (usize k = 0u; k < m_vx.size(); ++k) {
        energy += 0.5 * (static_cast<f64>(m_vx[k]) * m_vx[k] + static_cast<f64>(m_vz[k]) * m_vz[k]);
    }
    return static_cast<f32>(energy);
}

bool WorldField::HasNonFinite() const noexcept {
    for (f32 v : m_vx) {
        if (!std::isfinite(v)) return true;
    }
    for (f32 v : m_vz) {
        if (!std::isfinite(v)) return true;
    }
    for (f32 v : m_ripple_curr) {
        if (!std::isfinite(v)) return true;
    }
    return false;
}

usize WorldField::VramFootprintBytes() const noexcept {
    if (!m_active) return 0u;
    const usize cells = static_cast<usize>(m_desc.width) * static_cast<usize>(m_desc.height);
    // Ping-pong vel (8 B), pressure (4 B), div (2 B), obstacle (1 B), curl_tile (4 B), ripple (8 B), export (8 B).
    return cells * 35u;
}

} // namespace vfx
