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

[[nodiscard]] f32 sample_range(f32 lo, f32 hi, core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 safe_lo = std::isfinite(lo) ? lo : 0.0f;
    const f32 safe_hi = std::isfinite(hi) ? hi : safe_lo;
    if (safe_hi <= safe_lo) return safe_lo;
    return safe_lo + (safe_hi - safe_lo) * rng.next_f32();
}

[[nodiscard]] Vec3 sample_unit_sphere(core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 z = rng.next_f32() * kUnitToSignedScale - kUnitToSignedBias;
    const f32 phi = rng.next_f32() * kTwoPi;
    const f32 r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return Vec3{r * std::cos(phi), z, r * std::sin(phi)};
}

[[nodiscard]] Vec3 sample_cone_direction(f32 half_angle_rad, core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 safe_angle = std::isfinite(half_angle_rad) ? std::clamp(half_angle_rad, 0.0f, kMaxConeHalfAngle) : 0.0f;
    const f32 cos_max = std::cos(safe_angle);
    const f32 cos_theta = cos_max + (1.0f - cos_max) * rng.next_f32();
    const f32 sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    const f32 phi = rng.next_f32() * kTwoPi;
    return Vec3{sin_theta * std::cos(phi), cos_theta, sin_theta * std::sin(phi)};
}

void sample_emitter_spawn(Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng, Vec3& out_pos,
                          Vec3& out_vel) noexcept {
    const f32 speed = sample_range(cfg.speed_min, cfg.speed_max, rng);
    switch (cfg.shape) {
    case EmitterShape::Point: {
        out_pos = origin;
        out_vel = sample_unit_sphere(rng) * speed;
        return;
    }
    case EmitterShape::Sphere: {
        const Vec3 dir = sample_unit_sphere(rng);
        const f32 radius = std::max(0.0f, cfg.shape_extents.x) * std::cbrt(rng.next_f32());
        out_pos = origin + dir * radius;
        out_vel = dir * speed;
        return;
    }
    case EmitterShape::Cone: {
        const Vec3 dir = sample_cone_direction(cfg.cone_half_angle_rad, rng);
        out_pos = origin;
        out_vel = dir * speed;
        return;
    }
    case EmitterShape::Box: {
        const Vec3 ext{std::max(0.0f, cfg.shape_extents.x), std::max(0.0f, cfg.shape_extents.y),
                       std::max(0.0f, cfg.shape_extents.z)};
        out_pos = origin + Vec3{sample_range(-ext.x, ext.x, rng), sample_range(-ext.y, ext.y, rng),
                                sample_range(-ext.z, ext.z, rng)};
        out_vel = sample_unit_sphere(rng) * speed;
        return;
    }
    }
    out_pos = origin;
    out_vel = Vec3{0.0f};
}

} // namespace

void ParticlePool::reserve(usize capacity) {
    pos_x_.resize(capacity);
    pos_y_.resize(capacity);
    pos_z_.resize(capacity);
    vel_x_.resize(capacity);
    vel_y_.resize(capacity);
    vel_z_.resize(capacity);
    age_.resize(capacity);
    inv_max_life_.resize(capacity);
    size_start_.resize(capacity);
    size_end_.resize(capacity);
    size_curr_.resize(capacity);
    color_r_.resize(capacity);
    color_g_.resize(capacity);
    color_b_.resize(capacity);
    color_a_.resize(capacity);
    emissive_.resize(capacity);
    texture_slot_.resize(capacity);

    capacity_ = capacity;
    live_count_ = std::min(live_count_, capacity_);
}

void ParticlePool::clear() noexcept {
    live_count_ = 0u;
    spawn_accum_ = 0.0f;
}

bool ParticlePool::spawn(Vec3 position, Vec3 velocity, f32 max_life, f32 size_start, f32 size_end, LinearColor color,
                         f32 emissive, u32 texture_slot) noexcept {
    if (live_count_ >= capacity_ || !(max_life > 0.0f) || !std::isfinite(max_life)) {
        return false;
    }
    const usize i = live_count_++;
    pos_x_[i] = position.x;
    pos_y_[i] = position.y;
    pos_z_[i] = position.z;
    vel_x_[i] = velocity.x;
    vel_y_[i] = velocity.y;
    vel_z_[i] = velocity.z;
    age_[i] = 0.0f;
    inv_max_life_[i] = 1.0f / max_life;
    size_start_[i] = size_start;
    size_end_[i] = size_end;
    size_curr_[i] = size_start;
    color_r_[i] = color.r;
    color_g_[i] = color.g;
    color_b_[i] = color.b;
    color_a_[i] = color.a;
    emissive_[i] = emissive;
    texture_slot_[i] = texture_slot;
    return true;
}

u32 ParticlePool::emit_from_config(Vec3 origin, u32 count, const EmitterConfig& cfg,
                                   core::Xoshiro256PlusPlus& rng) noexcept {
    u32 spawned = 0u;
    for (u32 n = 0u; n < count && live_count_ < capacity_; ++n) {
        Vec3 pos{0.0f};
        Vec3 vel{0.0f};
        sample_emitter_spawn(origin, cfg, rng, pos, vel);
        const f32 life = sample_range(cfg.life_min, cfg.life_max, rng);
        if (spawn(pos, vel, life, cfg.size_start, cfg.size_end, cfg.start_color, cfg.emissive_start,
                  cfg.bindless_texture)) {
            ++spawned;
        }
    }
    return spawned;
}

void ParticlePool::swap_and_pop(usize index) noexcept {
    const usize last = live_count_ - 1u;
    if (index != last) {
        pos_x_[index] = pos_x_[last];
        pos_y_[index] = pos_y_[last];
        pos_z_[index] = pos_z_[last];
        vel_x_[index] = vel_x_[last];
        vel_y_[index] = vel_y_[last];
        vel_z_[index] = vel_z_[last];
        age_[index] = age_[last];
        inv_max_life_[index] = inv_max_life_[last];
        size_start_[index] = size_start_[last];
        size_end_[index] = size_end_[last];
        size_curr_[index] = size_curr_[last];
        color_r_[index] = color_r_[last];
        color_g_[index] = color_g_[last];
        color_b_[index] = color_b_[last];
        color_a_[index] = color_a_[last];
        emissive_[index] = emissive_[last];
        texture_slot_[index] = texture_slot_[last];
    }
    --live_count_;
}

void ParticlePool::simulate(f32 dt, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept {
    simulate(dt, Vec3{0.0f}, cfg, rng);
}

void ParticlePool::simulate(f32 dt, Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt)) return;

    const f32 safe_drag = (std::isfinite(cfg.drag) && cfg.drag > 0.0f) ? cfg.drag : 0.0f;
    const f32 drag_factor = std::exp(-safe_drag * dt);
    const f32 gx = cfg.gravity.x * dt;
    const f32 gy = cfg.gravity.y * dt;
    const f32 gz = cfg.gravity.z * dt;
    const bool use_oklab = cfg.gradient_space == GradientSpace::Oklab;
    const Oklab ok_start = use_oklab ? to_oklab(cfg.start_color) : Oklab{};
    const Oklab ok_end = use_oklab ? to_oklab(cfg.end_color) : Oklab{};

    usize i = 0u;
    while (i < live_count_) {
        const f32 next_age = age_[i] + dt;
        const f32 t = next_age * inv_max_life_[i];
        if (!std::isfinite(t) || t >= 1.0f) {
            swap_and_pop(i);
            continue;
        }
        age_[i] = next_age;
        vel_x_[i] = vel_x_[i] * drag_factor + gx;
        vel_y_[i] = vel_y_[i] * drag_factor + gy;
        vel_z_[i] = vel_z_[i] * drag_factor + gz;
        pos_x_[i] += vel_x_[i] * dt;
        pos_y_[i] += vel_y_[i] * dt;
        pos_z_[i] += vel_z_[i] * dt;
        size_curr_[i] = size_start_[i] + (size_end_[i] - size_start_[i]) * t;

        const LinearColor c =
            use_oklab ? mix_oklab(ok_start, ok_end, t) : mix_linear(cfg.start_color, cfg.end_color, t);
        color_r_[i] = c.r;
        color_g_[i] = c.g;
        color_b_[i] = c.b;
        color_a_[i] = c.a;
        emissive_[i] = cfg.emissive_start + (cfg.emissive_end - cfg.emissive_start) * t;
        ++i;
    }

    if (cfg.spawn_rate > 0.0f && std::isfinite(cfg.spawn_rate) && live_count_ < capacity_) {
        spawn_accum_ += cfg.spawn_rate * dt;
        const f32 whole = std::floor(spawn_accum_);
        if (whole >= 1.0f) {
            const f32 remaining = static_cast<f32>(capacity_ - live_count_);
            const auto to_spawn = static_cast<u32>(std::min(whole, remaining));
            spawn_accum_ -= whole;
            (void)emit_from_config(origin, to_spawn, cfg, rng);
        }
    }
}

void ParticlePool::emit_billboards(const Vec3& camera_pos, std::vector<SpriteInstance>& out) const {
    out.clear();
    if (out.capacity() < live_count_) {
        out.reserve(live_count_);
    }
    for (usize i = 0u; i < live_count_; ++i) {
        const Vec3 world_pos{pos_x_[i], pos_y_[i], pos_z_[i]};
        const Vec3 d = world_pos - camera_pos;
        const f32 depth = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        const f32 s = size_curr_[i];
        out.push_back(SpriteInstance{world_pos, Vec2{s, s}, depth, texture_slot_[i]});
    }
    std::ranges::sort(out,
                      [](const SpriteInstance& a, const SpriteInstance& b) { return a.camera_depth > b.camera_depth; });
}

} // namespace client
