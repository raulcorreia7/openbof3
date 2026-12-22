#include <engine/client/particles.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client {

namespace {

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kMaxConeHalfAngle = std::numbers::pi_v<f32>;
constexpr f32 kUnitToSignedScale = 2.0f;
constexpr f32 kUnitToSignedBias = 1.0f;

[[nodiscard]] f32 SampleRange(f32 lo, f32 hi, core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 safe_lo = std::isfinite(lo) ? lo : 0.0f;
    const f32 safe_hi = std::isfinite(hi) ? hi : safe_lo;
    if (safe_hi <= safe_lo) return safe_lo;
    return safe_lo + (safe_hi - safe_lo) * rng.NextF32();
}

[[nodiscard]] Vec3 SampleUnitSphere(core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 z = rng.NextF32() * kUnitToSignedScale - kUnitToSignedBias;
    const f32 phi = rng.NextF32() * kTwoPi;
    const f32 r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return Vec3{r * std::cos(phi), z, r * std::sin(phi)};
}

[[nodiscard]] Vec3 SampleConeDirection(f32 half_angle_rad, core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 safe_angle = std::isfinite(half_angle_rad) ? std::clamp(half_angle_rad, 0.0f, kMaxConeHalfAngle) : 0.0f;
    const f32 cos_max = std::cos(safe_angle);
    const f32 cos_theta = cos_max + (1.0f - cos_max) * rng.NextF32();
    const f32 sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    const f32 phi = rng.NextF32() * kTwoPi;
    return Vec3{sin_theta * std::cos(phi), cos_theta, sin_theta * std::sin(phi)};
}

void SampleEmitterSpawn(Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng, Vec3& out_pos,
                        Vec3& out_vel) noexcept {
    const f32 speed = SampleRange(cfg.speed_min, cfg.speed_max, rng);
    switch (cfg.shape) {
    case EmitterShape::Point: {
        out_pos = origin;
        out_vel = SampleUnitSphere(rng) * speed;
        return;
    }
    case EmitterShape::Sphere: {
        const Vec3 dir = SampleUnitSphere(rng);
        const f32 radius = std::max(0.0f, cfg.shape_extents.x) * std::cbrt(rng.NextF32());
        out_pos = origin + dir * radius;
        out_vel = dir * speed;
        return;
    }
    case EmitterShape::Cone: {
        const Vec3 dir = SampleConeDirection(cfg.cone_half_angle_rad, rng);
        out_pos = origin;
        out_vel = dir * speed;
        return;
    }
    case EmitterShape::Box: {
        const Vec3 ext{std::max(0.0f, cfg.shape_extents.x), std::max(0.0f, cfg.shape_extents.y),
                       std::max(0.0f, cfg.shape_extents.z)};
        out_pos = origin + Vec3{SampleRange(-ext.x, ext.x, rng), SampleRange(-ext.y, ext.y, rng),
                                SampleRange(-ext.z, ext.z, rng)};
        out_vel = SampleUnitSphere(rng) * speed;
        return;
    }
    }
    out_pos = origin;
    out_vel = Vec3{0.0f};
}

} // namespace

void ParticlePool::reserve(usize capacity) {
    m_pos_x.resize(capacity);
    m_pos_y.resize(capacity);
    m_pos_z.resize(capacity);
    m_vel_x.resize(capacity);
    m_vel_y.resize(capacity);
    m_vel_z.resize(capacity);
    m_age.resize(capacity);
    m_inv_max_life.resize(capacity);
    m_size_start.resize(capacity);
    m_size_end.resize(capacity);
    m_size_curr.resize(capacity);
    m_color_r.resize(capacity);
    m_color_g.resize(capacity);
    m_color_b.resize(capacity);
    m_color_a.resize(capacity);
    m_emissive.resize(capacity);
    m_texture_slot.resize(capacity);

    m_capacity = capacity;
    m_live_count = std::min(m_live_count, m_capacity);
}

void ParticlePool::clear() noexcept {
    m_live_count = 0u;
    m_spawn_accum = 0.0f;
}

bool ParticlePool::Spawn(Vec3 position, Vec3 velocity, f32 max_life, f32 size_start, f32 size_end, LinearColor color,
                         f32 emissive, u32 texture_slot) noexcept {
    if (m_live_count >= m_capacity || !(max_life > 0.0f) || !std::isfinite(max_life)) {
        return false;
    }
    const usize i = m_live_count++;
    m_pos_x[i] = position.x;
    m_pos_y[i] = position.y;
    m_pos_z[i] = position.z;
    m_vel_x[i] = velocity.x;
    m_vel_y[i] = velocity.y;
    m_vel_z[i] = velocity.z;
    m_age[i] = 0.0f;
    m_inv_max_life[i] = 1.0f / max_life;
    m_size_start[i] = size_start;
    m_size_end[i] = size_end;
    m_size_curr[i] = size_start;
    m_color_r[i] = color.r;
    m_color_g[i] = color.g;
    m_color_b[i] = color.b;
    m_color_a[i] = color.a;
    m_emissive[i] = emissive;
    m_texture_slot[i] = texture_slot;
    return true;
}

u32 ParticlePool::EmitFromConfig(Vec3 origin, u32 count, const EmitterConfig& cfg,
                                 core::Xoshiro256PlusPlus& rng) noexcept {
    u32 spawned = 0u;
    for (u32 n = 0u; n < count && m_live_count < m_capacity; ++n) {
        Vec3 pos{0.0f};
        Vec3 vel{0.0f};
        SampleEmitterSpawn(origin, cfg, rng, pos, vel);
        const f32 life = SampleRange(cfg.life_min, cfg.life_max, rng);
        if (Spawn(pos, vel, life, cfg.size_start, cfg.size_end, cfg.start_color, cfg.emissive_start,
                  cfg.bindless_texture)) {
            ++spawned;
        }
    }
    return spawned;
}

void ParticlePool::SwapAndPop(usize index) noexcept {
    const usize last = m_live_count - 1u;
    if (index != last) {
        m_pos_x[index] = m_pos_x[last];
        m_pos_y[index] = m_pos_y[last];
        m_pos_z[index] = m_pos_z[last];
        m_vel_x[index] = m_vel_x[last];
        m_vel_y[index] = m_vel_y[last];
        m_vel_z[index] = m_vel_z[last];
        m_age[index] = m_age[last];
        m_inv_max_life[index] = m_inv_max_life[last];
        m_size_start[index] = m_size_start[last];
        m_size_end[index] = m_size_end[last];
        m_size_curr[index] = m_size_curr[last];
        m_color_r[index] = m_color_r[last];
        m_color_g[index] = m_color_g[last];
        m_color_b[index] = m_color_b[last];
        m_color_a[index] = m_color_a[last];
        m_emissive[index] = m_emissive[last];
        m_texture_slot[index] = m_texture_slot[last];
    }
    --m_live_count;
}

void ParticlePool::Simulate(f32 dt, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept {
    Simulate(dt, Vec3{0.0f}, cfg, rng);
}

void ParticlePool::Simulate(f32 dt, Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt)) return;

    const f32 safe_drag = (std::isfinite(cfg.drag) && cfg.drag > 0.0f) ? cfg.drag : 0.0f;
    const f32 drag_factor = std::exp(-safe_drag * dt);
    const f32 gx = cfg.gravity.x * dt;
    const f32 gy = cfg.gravity.y * dt;
    const f32 gz = cfg.gravity.z * dt;
    const bool use_oklab = cfg.gradient_space == GradientSpace::Oklab;
    const Oklab ok_start = use_oklab ? ToOklab(cfg.start_color) : Oklab{};
    const Oklab ok_end = use_oklab ? ToOklab(cfg.end_color) : Oklab{};

    usize i = 0u;
    while (i < m_live_count) {
        const f32 next_age = m_age[i] + dt;
        const f32 t = next_age * m_inv_max_life[i];
        if (!std::isfinite(t) || t >= 1.0f) {
            SwapAndPop(i);
            continue;
        }
        m_age[i] = next_age;
        m_vel_x[i] = m_vel_x[i] * drag_factor + gx;
        m_vel_y[i] = m_vel_y[i] * drag_factor + gy;
        m_vel_z[i] = m_vel_z[i] * drag_factor + gz;
        m_pos_x[i] += m_vel_x[i] * dt;
        m_pos_y[i] += m_vel_y[i] * dt;
        m_pos_z[i] += m_vel_z[i] * dt;
        m_size_curr[i] = m_size_start[i] + (m_size_end[i] - m_size_start[i]) * t;

        const LinearColor c = use_oklab ? MixOklab(ok_start, ok_end, t) : MixLinear(cfg.start_color, cfg.end_color, t);
        m_color_r[i] = c.r;
        m_color_g[i] = c.g;
        m_color_b[i] = c.b;
        m_color_a[i] = c.a;
        m_emissive[i] = cfg.emissive_start + (cfg.emissive_end - cfg.emissive_start) * t;
        ++i;
    }

    if (cfg.spawn_rate > 0.0f && std::isfinite(cfg.spawn_rate) && m_live_count < m_capacity) {
        m_spawn_accum += cfg.spawn_rate * dt;
        const f32 whole = std::floor(m_spawn_accum);
        if (whole >= 1.0f) {
            const f32 remaining = static_cast<f32>(m_capacity - m_live_count);
            const auto to_spawn = static_cast<u32>(std::min(whole, remaining));
            m_spawn_accum -= whole;
            (void)EmitFromConfig(origin, to_spawn, cfg, rng);
        }
    }
}

void ParticlePool::EmitBillboards(const Vec3& camera_pos, std::vector<SpriteInstance>& out) const {
    out.clear();
    if (out.capacity() < m_live_count) {
        out.reserve(m_live_count);
    }
    for (usize i = 0u; i < m_live_count; ++i) {
        const Vec3 world_pos{m_pos_x[i], m_pos_y[i], m_pos_z[i]};
        const Vec3 d = world_pos - camera_pos;
        const f32 depth = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        const f32 s = m_size_curr[i];
        out.push_back(SpriteInstance{world_pos, Vec2{s, s}, depth, m_texture_slot[i]});
    }
    std::ranges::sort(out,
                      [](const SpriteInstance& a, const SpriteInstance& b) { return a.camera_depth > b.camera_depth; });
}

} // namespace client
