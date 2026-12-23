#include <engine/client/gpu_particles.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace client {

namespace {

using namespace core::literals;

constexpr f32 kTwoPi = 2.0f * std::numbers::pi_v<f32>;
constexpr f32 kMinSpan = 1e-4f;
constexpr f32 kMinNormalLenSq = 1e-12f;

struct PresetSpec {
    f32 spawn_rate, life_min, life_max, speed_min, speed_max, drag, restitution, gravity_y;
    f32 size_start, size_end, emissive_start, emissive_end;
    LinearColor start_color, end_color;
    FlipbookDesc flipbook;
    u32 initial_burst;
};

// clang-format off
constexpr PresetSpec kSparkSpec{60.0f, 0.25f, 0.65f, 3.0f, 8.0f, 0.6f, 0.55f, kDefaultGpuParticleGravityY,
    0.14f, 0.02f, 6.0f, 0.2f, {1.0f, 0.62f, 0.18f, 1.0f}, {0.8f, 0.15f, 0.05f, 0.0f}, {2u, 2u, 12.0f, true}, 24u};
constexpr PresetSpec kEmberSpec{40.0f, 0.8f, 2.2f, 0.8f, 2.4f, 0.4f, kDefaultGpuParticleRestitution, 2.2f,
    0.18f, 0.04f, 8.0f, 0.0f, {1.0f, 0.45f, 0.08f, 1.0f}, {0.25f, 0.04f, 0.0f, 0.0f}, {4u, 4u, 16.0f, false}, 0u};
// clang-format on

[[nodiscard]] GpuEmitterPreset BuildPreset(StrID id, const PresetSpec& s) noexcept {
    GpuEmitterPreset p{};
    p.id = id;
    p.spawn_rate = s.spawn_rate;
    p.life_min = s.life_min;
    p.life_max = s.life_max;
    p.speed_min = s.speed_min;
    p.speed_max = s.speed_max;
    p.drag = s.drag;
    p.restitution = s.restitution;
    p.gravity = Vec3{0.0f, s.gravity_y, 0.0f};
    p.size_curve = Curve4::Linear(s.size_start, s.size_end);
    p.emissive_curve = Curve4::Linear(s.emissive_start, s.emissive_end);
    p.alpha_curve = Curve4::Linear(1.0f, 0.0f);
    p.start_color = s.start_color;
    p.end_color = s.end_color;
    p.flipbook = s.flipbook;
    if (s.initial_burst > 0u) {
        p.bursts[0] = GpuParticleBurst{0.0f, s.initial_burst, 0u, 0.0f};
        p.burst_count = 1u;
    }
    return p;
}

[[nodiscard]] f32 SampleRange(f32 lo, f32 hi, core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 a = std::isfinite(lo) ? lo : 0.0f;
    const f32 b = std::isfinite(hi) ? hi : a;
    return b <= a ? a : a + (b - a) * rng.NextF32();
}

[[nodiscard]] Vec3 SampleDirection(core::Xoshiro256PlusPlus& rng) noexcept {
    const f32 z = rng.NextF32() * 2.0f - 1.0f;
    const f32 phi = rng.NextF32() * kTwoPi;
    const f32 r = std::sqrt(std::max(0.0f, 1.0f - z * z));
    return Vec3{r * std::cos(phi), z, r * std::sin(phi)};
}

[[nodiscard]] f32 ComputeFlipbookFrame(f32 age, const FlipbookDesc& d) noexcept {
    const u32 total = std::max(1u, d.columns * d.rows);
    if (total <= 1u || !(d.fps > 0.0f)) return 0.0f;
    const f32 raw = std::max(0.0f, age) * d.fps;
    return d.loop ? std::floor(std::fmod(raw, static_cast<f32>(total)))
                  : std::min(std::floor(raw), static_cast<f32>(total - 1u));
}

[[nodiscard]] bool CollideWithDepth(Vec3& pos, Vec3& vel, const SceneDepthSurface& depth,
                                    const GpuEmitterPreset& preset) noexcept {
    const f32 floor_y = depth.SampleHeight(pos.x, pos.z) + preset.collision_thickness;
    if (pos.y >= floor_y || vel.y >= 0.0f) return false;
    const Vec3 n = depth.SampleNormal(pos.x, pos.z);
    const f32 vn = math::Dot(vel, n);
    if (vn >= 0.0f) return false;
    const f32 rest = std::clamp(preset.restitution, 0.0f, 1.0f);
    const f32 fric = std::clamp(preset.friction, 0.0f, 1.0f);
    vel = (vel - n * vn) * (1.0f - fric) - (n * vn) * rest;
    pos.y = floor_y;
    return true;
}

[[nodiscard]] GpuParticle MakeSpawnRecord(const Vec3& pos, const Vec3& vel, f32 max_life,
                                          const GpuEmitterPreset& preset) noexcept {
    return GpuParticle{Vec4{pos.x, pos.y, pos.z, 0.0f}, Vec4{vel.x, vel.y, vel.z, 1.0f / max_life},
                       Vec4{preset.start_color.r, preset.start_color.g, preset.start_color.b,
                            preset.start_color.a * preset.alpha_curve.Sample(0.0f)},
                       Vec4{preset.size_curve.Sample(0.0f), preset.emissive_curve.Sample(0.0f), 0.0f,
                            static_cast<f32>(kGpuParticleFlagAlive)}};
}

} // namespace

f32 Curve4::Sample(f32 t) const noexcept {
    if (count == 0u) return 0.0f;
    const f32 ct = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
    const u32 n = std::min<u32>(count, static_cast<u32>(kMaxCurveKeys));
    if (n == 1u || ct <= keys[0].t) return keys[0].value;
    for (u32 i = 1u; i < n; ++i) {
        if (ct <= keys[i].t) {
            const f32 span = keys[i].t - keys[i - 1u].t;
            return span > kMinSpan
                       ? keys[i - 1u].value + (keys[i].value - keys[i - 1u].value) * ((ct - keys[i - 1u].t) / span)
                       : keys[i].value;
        }
    }
    return keys[n - 1u].value;
}

bool SceneDepthSurface::Valid() const noexcept {
    return width >= 2u && height >= 2u && heights.size() >= static_cast<usize>(width) * static_cast<usize>(height);
}

f32 SceneDepthSurface::SampleHeight(f32 world_x, f32 world_z) const noexcept {
    if (!Valid()) return 0.0f;
    const f32 u = std::clamp((world_x - world_min.x) / std::max(world_max.x - world_min.x, kMinSpan), 0.0f, 1.0f);
    const f32 v = std::clamp((world_z - world_min.y) / std::max(world_max.y - world_min.y, kMinSpan), 0.0f, 1.0f);
    const f32 fx = u * static_cast<f32>(width - 1u);
    const f32 fz = v * static_cast<f32>(height - 1u);
    const u32 x0 = std::min(static_cast<u32>(fx), width - 2u);
    const u32 z0 = std::min(static_cast<u32>(fz), height - 2u);
    const f32 sx = fx - static_cast<f32>(x0);
    const f32 sz = fz - static_cast<f32>(z0);
    const usize s = width;
    const f32 hx0 = heights[z0 * s + x0] + (heights[z0 * s + x0 + 1u] - heights[z0 * s + x0]) * sx;
    const f32 hx1 = heights[(z0 + 1u) * s + x0] + (heights[(z0 + 1u) * s + x0 + 1u] - heights[(z0 + 1u) * s + x0]) * sx;
    return hx0 + (hx1 - hx0) * sz;
}

Vec3 SceneDepthSurface::SampleNormal(f32 world_x, f32 world_z) const noexcept {
    if (!Valid()) return Vec3{0.0f, 1.0f, 0.0f};
    const f32 dx = std::max((world_max.x - world_min.x) / static_cast<f32>(width - 1u), kMinSpan);
    const f32 dz = std::max((world_max.y - world_min.y) / static_cast<f32>(height - 1u), kMinSpan);
    const Vec3 n{-(SampleHeight(world_x + dx, world_z) - SampleHeight(world_x - dx, world_z)) / (2.0f * dx), 1.0f,
                 -(SampleHeight(world_x, world_z + dz) - SampleHeight(world_x, world_z - dz)) / (2.0f * dz)};
    const f32 len_sq = math::LengthSq(n);
    return (std::isfinite(len_sq) && len_sq > kMinNormalLenSq) ? n * (1.0f / std::sqrt(len_sq))
                                                               : Vec3{0.0f, 1.0f, 0.0f};
}

GpuEmitterPreset MakeSparkEmitterPreset() noexcept {
    return BuildPreset("vfx.spark_burst"_id, kSparkSpec);
}
GpuEmitterPreset MakeFireEmberEmitterPreset() noexcept {
    return BuildPreset("vfx.fire_ember"_id, kEmberSpec);
}

void GpuParticleSystem::Reserve(usize capacity) {
    m_capacity = capacity;
    for (auto& buf : m_buffers) buf.assign(capacity, GpuParticle{});
    m_soa.Reserve(capacity);
    Clear();
}

void GpuParticleSystem::Clear() noexcept {
    m_read_index = 0u;
    m_live_count = 0u;
    m_collision_count = 0u;
    m_pending_burst = 0u;
    m_spawn_accum = 0.0f;
    m_emitter_time = 0.0f;
    m_burst_fired_count.fill(0u);
    m_soa.Clear();
    m_draw_args = GpuDrawIndirectArgs{};
    m_dispatch_args = GpuDispatchIndirectArgs{};
}

void GpuParticleSystem::SetPreset(const GpuEmitterPreset& preset) noexcept {
    m_preset = preset;
    m_emitter_time = 0.0f;
    m_burst_fired_count.fill(0u);
}

bool GpuParticleSystem::SpawnParticle(const Vec3& pos, const Vec3& vel, f32 max_life) noexcept {
    if (m_live_count >= m_capacity || !(max_life > 0.0f) || !std::isfinite(max_life)) return false;
    m_buffers[m_read_index][m_live_count++] = MakeSpawnRecord(pos, vel, max_life, m_preset);
    SyncSoaAndArgs();
    return true;
}

void GpuParticleSystem::EmitCount(u32 count, core::Xoshiro256PlusPlus& rng, std::vector<GpuParticle>& dst) noexcept {
    const Vec3 origin = m_socket_pos + m_preset.socket_offset;
    for (u32 n = 0u; n < count && m_live_count < m_capacity; ++n) {
        const f32 speed = SampleRange(m_preset.speed_min, m_preset.speed_max, rng);
        const f32 life = SampleRange(m_preset.life_min, m_preset.life_max, rng);
        if (!(life > 0.0f)) continue;
        const Vec3 vel = SampleDirection(rng) * speed + m_socket_dir * (speed * 0.5f);
        dst[m_live_count++] = MakeSpawnRecord(origin, vel, life, m_preset);
    }
}

void GpuParticleSystem::EmitScheduledBursts(f32 prev_time, f32 next_time, core::Xoshiro256PlusPlus& rng,
                                            std::vector<GpuParticle>& dst) noexcept {
    const u32 n = std::min<u32>(m_preset.burst_count, static_cast<u32>(kMaxEmitterBursts));
    for (u32 i = 0u; i < n; ++i) {
        const GpuParticleBurst& b = m_preset.bursts[i];
        while (b.count > 0u && m_burst_fired_count[i] <= b.repeat_count) {
            const f32 t = b.time_sec + static_cast<f32>(m_burst_fired_count[i]) * b.repeat_interval_sec;
            if (t > next_time || (t < prev_time && m_burst_fired_count[i] > 0u)) break;
            EmitCount(b.count, rng, dst);
            ++m_burst_fired_count[i];
            if (!(b.repeat_interval_sec > 0.0f)) break;
        }
    }
}

void GpuParticleSystem::EmitContinuous(f32 dt, core::Xoshiro256PlusPlus& rng, std::vector<GpuParticle>& dst) noexcept {
    if (!(m_preset.spawn_rate > 0.0f) || !std::isfinite(m_preset.spawn_rate) || m_live_count >= m_capacity) return;
    m_spawn_accum += m_preset.spawn_rate * dt;
    const f32 whole = std::floor(m_spawn_accum);
    if (whole < 1.0f) return;
    m_spawn_accum -= whole;
    EmitCount(static_cast<u32>(std::min(whole, static_cast<f32>(m_capacity - m_live_count))), rng, dst);
}

void GpuParticleSystem::Step(f32 dt, core::Xoshiro256PlusPlus& rng, const SceneDepthSurface* depth_surface) noexcept {
    if (!(dt > 0.0f) || !std::isfinite(dt) || m_capacity == 0u) return;
    const u32 write_idx = 1u - m_read_index;
    const auto& src = m_buffers[m_read_index];
    auto& dst = m_buffers[write_idx];
    const u32 src_count = m_live_count;
    const f32 prev_time = m_emitter_time;
    m_emitter_time += dt;
    const f32 drag_factor = std::exp(-std::max(0.0f, m_preset.drag) * dt);
    const bool has_depth = depth_surface != nullptr && depth_surface->Valid();
    u32 out_count = 0u;
    for (u32 i = 0u; i < src_count; ++i) {
        const GpuParticle& in_p = src[i];
        const f32 next_age = in_p.pos_age.w + dt;
        const f32 life_t = next_age * in_p.vel_inv_life.w;
        if (!std::isfinite(life_t) || life_t >= 1.0f || !(in_p.vel_inv_life.w > 0.0f)) continue;
        Vec3 vel{in_p.vel_inv_life.x * drag_factor + m_preset.gravity.x * dt,
                 in_p.vel_inv_life.y * drag_factor + m_preset.gravity.y * dt,
                 in_p.vel_inv_life.z * drag_factor + m_preset.gravity.z * dt};
        Vec3 pos{in_p.pos_age.x + vel.x * dt, in_p.pos_age.y + vel.y * dt, in_p.pos_age.z + vel.z * dt};
        u32 flags = kGpuParticleFlagAlive;
        if (has_depth && CollideWithDepth(pos, vel, *depth_surface, m_preset)) {
            flags |= kGpuParticleFlagCollided;
            ++m_collision_count;
        }
        const LinearColor c = MixLinear(m_preset.start_color, m_preset.end_color, life_t);
        dst[out_count++] =
            GpuParticle{Vec4{pos.x, pos.y, pos.z, next_age}, Vec4{vel.x, vel.y, vel.z, in_p.vel_inv_life.w},
                        Vec4{c.r, c.g, c.b, c.a * m_preset.alpha_curve.Sample(life_t)},
                        Vec4{m_preset.size_curve.Sample(life_t), m_preset.emissive_curve.Sample(life_t),
                             ComputeFlipbookFrame(next_age, m_preset.flipbook), static_cast<f32>(flags)}};
    }
    m_live_count = out_count;
    m_read_index = write_idx;
    EmitScheduledBursts(prev_time, m_emitter_time, rng, dst);
    if (m_pending_burst > 0u) EmitCount(std::exchange(m_pending_burst, 0u), rng, dst);
    EmitContinuous(dt, rng, dst);
    SyncSoaAndArgs();
}

void GpuParticleSystem::SyncSoaAndArgs() noexcept {
    const auto& buf = m_buffers[m_read_index];
    for (u32 i = 0u; i < m_live_count; ++i) {
        const GpuParticle& p = buf[i];
        m_soa.pos_x[i] = p.pos_age.x;
        m_soa.pos_y[i] = p.pos_age.y;
        m_soa.pos_z[i] = p.pos_age.z;
        m_soa.age[i] = p.pos_age.w;
        m_soa.vel_x[i] = p.vel_inv_life.x;
        m_soa.vel_y[i] = p.vel_inv_life.y;
        m_soa.vel_z[i] = p.vel_inv_life.z;
        m_soa.inv_life[i] = p.vel_inv_life.w;
        m_soa.size[i] = p.size_emissive_frame_flags.x;
        m_soa.emissive[i] = p.size_emissive_frame_flags.y;
        m_soa.frame[i] = p.size_emissive_frame_flags.z;
        m_soa.flags[i] = static_cast<u32>(p.size_emissive_frame_flags.w);
    }
    m_draw_args = GpuDrawIndirectArgs{kGpuParticleQuadVertexCount, m_live_count, 0u, 0u};
    m_dispatch_args =
        GpuDispatchIndirectArgs{(m_live_count + kGpuParticleWorkgroupSize - 1u) / kGpuParticleWorkgroupSize, 1u, 1u};
}

} // namespace client
