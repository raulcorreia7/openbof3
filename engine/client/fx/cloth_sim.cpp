#include <engine/client/cloth_sim.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

constexpr f32 kMinDistEps = 1e-6f;
constexpr usize kDefaultColliderReserve = 16u;
constexpr usize kGridConstraintsPerVertex = 6u;

[[nodiscard]] Vec3 ClosestPointOnSegment(const Vec3& p, const Vec3& a, const Vec3& b) noexcept {
    const Vec3 ab = b - a;
    const f32 len_sq = math::LengthSq(ab);
    if (len_sq <= kMinDistEps) return a;
    const f32 t = std::clamp(math::Dot(p - a, ab) / len_sq, 0.0f, 1.0f);
    return a + ab * t;
}

} // namespace

void ClothSolver::ResetState() noexcept {
    m_positions.clear();
    m_prev_positions.clear();
    m_inv_mass.clear();
    m_constraints.clear();
    m_pins.clear();
    m_accumulator = 0.0f;
}

void ClothSolver::AddConstraint(u32 a, u32 b, f32 compliance, bool is_bend) {
    if (a >= m_positions.size() || b >= m_positions.size() || a == b) return;
    ClothConstraint c{};
    c.a = a;
    c.b = b;
    c.rest_length = math::Length(m_positions[b] - m_positions[a]);
    c.compliance = std::max(0.0f, compliance);
    c.lambda = 0.0f;
    c.is_bend = is_bend;
    m_constraints.push_back(c);
}

void ClothSolver::InitChain(u32 count, const Vec3& start, const Vec3& step, f32 particle_mass) {
    ResetState();
    if (count == 0u) return;
    const f32 inv_m = particle_mass > kMinDistEps ? (1.0f / particle_mass) : 0.0f;
    m_positions.reserve(count);
    m_prev_positions.reserve(count);
    m_inv_mass.reserve(count);
    m_constraints.reserve(static_cast<usize>(count) * 2u);
    m_colliders.reserve(std::max(m_colliders.capacity(), kDefaultColliderReserve));

    for (u32 i = 0u; i < count; ++i) {
        const Vec3 p = start + step * static_cast<f32>(i);
        m_positions.push_back(p);
        m_prev_positions.push_back(p);
        m_inv_mass.push_back(inv_m);
    }
    for (u32 i = 0u; i + 1u < count; ++i) {
        AddConstraint(i, i + 1u, m_config.stretch_compliance, false);
    }
    for (u32 i = 0u; i + 2u < count; ++i) {
        AddConstraint(i, i + 2u, m_config.bend_compliance, true);
    }
}

void ClothSolver::InitGrid(u32 width, u32 height, const Vec3& origin, const Vec3& right_step, const Vec3& down_step,
                           f32 particle_mass) {
    ResetState();
    if (width == 0u || height == 0u) return;
    const usize total = static_cast<usize>(width) * static_cast<usize>(height);
    const f32 inv_m = particle_mass > kMinDistEps ? (1.0f / particle_mass) : 0.0f;
    m_positions.reserve(total);
    m_prev_positions.reserve(total);
    m_inv_mass.reserve(total);
    m_constraints.reserve(total * kGridConstraintsPerVertex);
    m_colliders.reserve(std::max(m_colliders.capacity(), kDefaultColliderReserve));

    const auto idx = [width](u32 x, u32 y) -> u32 { return y * width + x; };
    for (u32 y = 0u; y < height; ++y) {
        for (u32 x = 0u; x < width; ++x) {
            const Vec3 p = origin + right_step * static_cast<f32>(x) + down_step * static_cast<f32>(y);
            m_positions.push_back(p);
            m_prev_positions.push_back(p);
            m_inv_mass.push_back(inv_m);
        }
    }
    for (u32 y = 0u; y < height; ++y) {
        for (u32 x = 0u; x < width; ++x) {
            if (x + 1u < width) AddConstraint(idx(x, y), idx(x + 1u, y), m_config.stretch_compliance, false);
            if (y + 1u < height) AddConstraint(idx(x, y), idx(x, y + 1u), m_config.stretch_compliance, false);
            if (x + 1u < width && y + 1u < height) {
                AddConstraint(idx(x, y), idx(x + 1u, y + 1u), m_config.stretch_compliance, false);
                AddConstraint(idx(x + 1u, y), idx(x, y + 1u), m_config.stretch_compliance, false);
            }
            if (x + 2u < width) AddConstraint(idx(x, y), idx(x + 2u, y), m_config.bend_compliance, true);
            if (y + 2u < height) AddConstraint(idx(x, y), idx(x, y + 2u), m_config.bend_compliance, true);
        }
    }
}

void ClothSolver::ReserveColliders(usize capacity) {
    m_colliders.reserve(capacity);
}

void ClothSolver::ClearColliders() noexcept {
    m_colliders.clear();
}

void ClothSolver::AddCapsuleCollider(const ClothCapsule& capsule) {
    m_colliders.push_back(capsule);
}

void ClothSolver::AddPin(u32 particle_index, StrID socket_id, const Vec3& local_offset) {
    if (particle_index >= m_positions.size()) return;
    m_inv_mass[particle_index] = 0.0f;
    ClothPin pin{};
    pin.particle_index = particle_index;
    pin.socket_id = socket_id;
    pin.local_offset = local_offset;
    pin.world_target = m_positions[particle_index];
    for (auto& existing : m_pins) {
        if (existing.particle_index == particle_index) {
            existing = pin;
            return;
        }
    }
    m_pins.push_back(pin);
}

void ClothSolver::SetPinTarget(u32 particle_index, const Vec3& world_pos) noexcept {
    for (auto& pin : m_pins) {
        if (pin.particle_index == particle_index) {
            pin.world_target = world_pos;
            return;
        }
    }
}

void ClothSolver::SetSocketTransform(StrID socket_id, const SocketTransform& xform) noexcept {
    for (auto& pin : m_pins) {
        if (pin.socket_id == socket_id) {
            pin.world_target = math::TransformPoint(xform.matrix, pin.local_offset);
        }
    }
}

void ClothSolver::Step(f32 dt_sec, const Vec3& wind_velocity, const Vec3& owner_velocity) noexcept {
    if (m_positions.empty() || !std::isfinite(dt_sec) || dt_sec <= 0.0f) return;
    const f32 fixed_dt = m_config.fixed_dt > kMinDistEps ? m_config.fixed_dt : kDefaultClothFixedDt;
    const f32 clamped_dt = std::min(dt_sec, std::max(fixed_dt, m_config.max_frame_dt));
    m_accumulator += clamped_dt;

    const u32 substeps = std::max<u32>(1u, m_config.substeps);
    const f32 h = fixed_dt / static_cast<f32>(substeps);

    while (m_accumulator >= fixed_dt) {
        m_accumulator -= fixed_dt;
        for (u32 s = 0u; s < substeps; ++s) {
            RunSubstep(h, wind_velocity, owner_velocity);
        }
    }
}

void ClothSolver::RunSubstep(f32 h, const Vec3& wind_velocity, const Vec3& owner_velocity) noexcept {
    const f32 damp = 1.0f - std::clamp(m_config.damping, 0.0f, 1.0f);
    const f32 h2 = h * h;
    const f32 inv_h = h > kMinDistEps ? (1.0f / h) : 0.0f;
    const Vec3 wind_force = wind_velocity * m_config.wind_drag;
    const Vec3 owner_drag = owner_velocity * (-m_config.velocity_drag);

    for (usize i = 0u; i < m_positions.size(); ++i) {
        if (m_inv_mass[i] <= 0.0f) continue;
        const Vec3 vel = (m_positions[i] - m_prev_positions[i]) * inv_h;
        const Vec3 accel = m_config.gravity + wind_force + owner_drag - vel * m_config.velocity_drag;
        const Vec3 next = m_positions[i] + (m_positions[i] - m_prev_positions[i]) * damp + accel * h2;
        m_prev_positions[i] = m_positions[i];
        m_positions[i] = next;
    }

    ApplyPins();
    for (auto& c : m_constraints) c.lambda = 0.0f;
    const u32 iters = std::max<u32>(1u, m_config.solver_iterations);
    for (u32 it = 0u; it < iters; ++it) {
        SolveConstraints(h);
        SolveCapsules();
        ApplyPins();
    }
}

void ClothSolver::SolveConstraints(f32 h) noexcept {
    const f32 inv_h2 = h > kMinDistEps ? (1.0f / (h * h)) : 0.0f;
    for (auto& c : m_constraints) {
        const f32 w0 = m_inv_mass[c.a];
        const f32 w1 = m_inv_mass[c.b];
        const f32 w_sum = w0 + w1;
        if (w_sum <= 0.0f) continue;
        const Vec3 diff = m_positions[c.b] - m_positions[c.a];
        const f32 dist = math::Length(diff);
        if (dist <= kMinDistEps) continue;
        const Vec3 n = diff * (1.0f / dist);
        const f32 violation = dist - c.rest_length;
        const f32 alpha_tilde = c.compliance * inv_h2;
        const f32 delta_lambda = (-violation - alpha_tilde * c.lambda) / (w_sum + alpha_tilde);
        c.lambda += delta_lambda;
        const Vec3 corr = n * delta_lambda;
        m_positions[c.a] -= corr * w0;
        m_positions[c.b] += corr * w1;
    }
}

void ClothSolver::SolveCapsules() noexcept {
    for (const auto& cap : m_colliders) {
        const f32 r = std::max(0.0f, cap.radius);
        for (usize i = 0u; i < m_positions.size(); ++i) {
            if (m_inv_mass[i] <= 0.0f) continue;
            const Vec3 closest = ClosestPointOnSegment(m_positions[i], cap.a, cap.b);
            const Vec3 diff = m_positions[i] - closest;
            const f32 dist_sq = math::LengthSq(diff);
            if (dist_sq >= r * r) continue;
            const Vec3 push_dir = dist_sq > kMinDistEps ? diff * (1.0f / std::sqrt(dist_sq)) : Vec3{0.0f, 1.0f, 0.0f};
            m_positions[i] = closest + push_dir * r;
        }
    }
}

void ClothSolver::ApplyPins() noexcept {
    for (const auto& pin : m_pins) {
        if (pin.particle_index >= m_positions.size()) continue;
        m_positions[pin.particle_index] = pin.world_target;
        m_prev_positions[pin.particle_index] = pin.world_target;
    }
}

} // namespace client
