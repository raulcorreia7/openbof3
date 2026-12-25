#pragma once

// Compute-ready double-buffered GPU particle system with data-driven emitter presets,
// lifetime curves, bursts, socket attachment, flipbooks, SceneDepth bounce collision,
// and indirect draw/dispatch argument emission. Zero steady-state heap allocations.

#include <engine/core/color.hpp>
#include <engine/core/math.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <vector>

namespace client {

using core::byte;
using core::f32;
using core::Span;
using core::StrID;
using core::u32;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;
using core::Xoshiro256PlusPlus;

inline constexpr usize kMaxCurveKeys = 4u;
inline constexpr usize kMaxEmitterBursts = 8u;
inline constexpr u32 kGpuParticleWorkgroupSize = 64u;
inline constexpr u32 kGpuParticleQuadVertexCount = 6u;
inline constexpr u32 kGpuParticleFlagAlive = 1u;
inline constexpr u32 kGpuParticleFlagCollided = 2u;
inline constexpr usize kGpuParticleBufferCount = 2u;
inline constexpr usize kGpuParticleStructBytes = 64u;
inline constexpr usize kGpuDrawArgsStructBytes = 16u;
inline constexpr usize kGpuDispatchArgsStructBytes = 12u;
inline constexpr f32 kDefaultGpuParticleLifeMin = 0.4f;
inline constexpr f32 kDefaultGpuParticleLifeMax = 1.2f;
inline constexpr f32 kDefaultGpuParticleSpeedMin = 1.0f;
inline constexpr f32 kDefaultGpuParticleSpeedMax = 4.0f;
inline constexpr f32 kDefaultGpuParticleGravityY = -9.81f;
inline constexpr f32 kDefaultGpuParticleRestitution = 0.45f;
inline constexpr f32 kDefaultGpuParticleFriction = 0.25f;
inline constexpr f32 kDefaultGpuParticleThickness = 0.05f;
inline constexpr f32 kDefaultGpuParticleSpawnRate = 30.0f;
inline constexpr f32 kDefaultGpuParticleSizeEnd = 0.1f;

inline constexpr usize kGpuParticleAlign = 16u;

// std430-compatible 64-byte particle record mirroring gpu_particles_sim.comp.
struct alignas(kGpuParticleAlign) GpuParticle {
    Vec4 pos_age{0.0f};
    Vec4 vel_inv_life{0.0f};
    Vec4 color{1.0f};
    Vec4 size_emissive_frame_flags{0.0f};
};
static_assert(sizeof(GpuParticle) == kGpuParticleStructBytes);

// Matches indirect draw command layout (vertex_count, instance_count, first_vertex, first_instance).
struct GpuDrawIndirectArgs {
    u32 vertex_count = kGpuParticleQuadVertexCount;
    u32 instance_count = 0u;
    u32 first_vertex = 0u;
    u32 first_instance = 0u;
};
static_assert(sizeof(GpuDrawIndirectArgs) == kGpuDrawArgsStructBytes);

struct GpuDispatchIndirectArgs {
    u32 group_x = 0u;
    u32 group_y = 1u;
    u32 group_z = 1u;
};
static_assert(sizeof(GpuDispatchIndirectArgs) == kGpuDispatchArgsStructBytes);

// Pre-allocated SOA mirror for SIMD CPU simulation and compute buffer staging.
struct GpuParticleSoa {
    std::vector<f32> pos_x;
    std::vector<f32> pos_y;
    std::vector<f32> pos_z;
    std::vector<f32> vel_x;
    std::vector<f32> vel_y;
    std::vector<f32> vel_z;
    std::vector<f32> age;
    std::vector<f32> inv_life;
    std::vector<f32> size;
    std::vector<f32> emissive;
    std::vector<f32> frame;
    std::vector<u32> flags;

    void Reserve(usize capacity) {
        pos_x.assign(capacity, 0.0f);
        pos_y.assign(capacity, 0.0f);
        pos_z.assign(capacity, 0.0f);
        vel_x.assign(capacity, 0.0f);
        vel_y.assign(capacity, 0.0f);
        vel_z.assign(capacity, 0.0f);
        age.assign(capacity, 0.0f);
        inv_life.assign(capacity, 0.0f);
        size.assign(capacity, 0.0f);
        emissive.assign(capacity, 0.0f);
        frame.assign(capacity, 0.0f);
        flags.assign(capacity, 0u);
    }
    void Clear() noexcept { std::ranges::fill(flags, 0u); }
};

struct FloatCurveKey {
    f32 t = 0.0f;
    f32 value = 0.0f;
};

struct Curve4 {
    std::array<FloatCurveKey, kMaxCurveKeys> keys{};
    u32 count = 0u;

    [[nodiscard]] f32 Sample(f32 t) const noexcept;
    [[nodiscard]] static Curve4 Constant(f32 value) noexcept { return Curve4{{{FloatCurveKey{0.0f, value}}}, 1u}; }
    [[nodiscard]] static Curve4 Linear(f32 start, f32 end) noexcept {
        return Curve4{{{FloatCurveKey{0.0f, start}, FloatCurveKey{1.0f, end}}}, 2u};
    }
};

struct FlipbookDesc {
    u32 columns = 1u;
    u32 rows = 1u;
    f32 fps = 0.0f;
    bool loop = true;
};

struct GpuParticleBurst {
    f32 time_sec = 0.0f;
    u32 count = 0u;
    u32 repeat_count = 0u;
    f32 repeat_interval_sec = 0.0f;
};

struct GpuEmitterPreset {
    StrID id{};
    f32 spawn_rate = kDefaultGpuParticleSpawnRate;
    f32 life_min = kDefaultGpuParticleLifeMin;
    f32 life_max = kDefaultGpuParticleLifeMax;
    f32 speed_min = kDefaultGpuParticleSpeedMin;
    f32 speed_max = kDefaultGpuParticleSpeedMax;
    f32 drag = 0.0f;
    f32 restitution = kDefaultGpuParticleRestitution;
    f32 friction = kDefaultGpuParticleFriction;
    f32 collision_thickness = kDefaultGpuParticleThickness;
    Vec3 gravity{0.0f, kDefaultGpuParticleGravityY, 0.0f};
    Vec3 socket_offset{0.0f};
    u32 socket_id = 0u;
    Curve4 size_curve = Curve4::Linear(1.0f, kDefaultGpuParticleSizeEnd);
    Curve4 emissive_curve = Curve4::Constant(0.0f);
    Curve4 alpha_curve = Curve4::Linear(1.0f, 0.0f);
    LinearColor start_color = kWhite;
    LinearColor end_color = kWhite;
    FlipbookDesc flipbook{};
    std::array<GpuParticleBurst, kMaxEmitterBursts> bursts{};
    u32 burst_count = 0u;
};

// CPU mirror of a SceneDepth heightfield for particle bounce collision tests.
struct SceneDepthSurface {
    u32 width = 0u;
    u32 height = 0u;
    Span<const f32> heights{};
    Vec2 world_min{0.0f};
    Vec2 world_max{1.0f};

    [[nodiscard]] bool Valid() const noexcept;
    [[nodiscard]] f32 SampleHeight(f32 world_x, f32 world_z) const noexcept;
    [[nodiscard]] Vec3 SampleNormal(f32 world_x, f32 world_z) const noexcept;
};

[[nodiscard]] GpuEmitterPreset MakeSparkEmitterPreset() noexcept;
[[nodiscard]] GpuEmitterPreset MakeFireEmberEmitterPreset() noexcept;

class GpuParticleSystem {
public:
    GpuParticleSystem() = default;

    void Reserve(usize capacity);
    void Clear() noexcept;

    void SetPreset(const GpuEmitterPreset& preset) noexcept;
    [[nodiscard]] const GpuEmitterPreset& Preset() const noexcept { return m_preset; }

    void SetSocketTransform(const Vec3& world_pos, const Vec3& direction = Vec3{0.0f, 1.0f, 0.0f}) noexcept {
        m_socket_pos = world_pos;
        m_socket_dir = math::SafeNormalize(direction, Vec3{0.0f, 1.0f, 0.0f});
    }
    void QueueBurst(u32 count) noexcept { m_pending_burst += count; }

    [[nodiscard]] bool SpawnParticle(const Vec3& pos, const Vec3& vel, f32 max_life) noexcept;

    void Step(f32 dt, core::Xoshiro256PlusPlus& rng, const SceneDepthSurface* depth_surface = nullptr) noexcept;

    [[nodiscard]] Span<const GpuParticle> ReadBuffer() const noexcept {
        return Span<const GpuParticle>{m_buffers[m_read_index]}.first(m_live_count);
    }
    [[nodiscard]] Span<const GpuParticle> WriteBuffer() const noexcept {
        return Span<const GpuParticle>{m_buffers[1u - m_read_index]};
    }
    [[nodiscard]] const GpuParticleSoa& Soa() const noexcept { return m_soa; }
    [[nodiscard]] u32 ActiveBufferIndex() const noexcept { return m_read_index; }
    [[nodiscard]] const GpuDrawIndirectArgs& DrawIndirectArgs() const noexcept { return m_draw_args; }
    [[nodiscard]] const GpuDispatchIndirectArgs& DispatchIndirectArgs() const noexcept { return m_dispatch_args; }
    [[nodiscard]] u32 LiveCount() const noexcept { return m_live_count; }
    [[nodiscard]] u32 CollisionCount() const noexcept { return m_collision_count; }
    [[nodiscard]] usize Capacity() const noexcept { return m_capacity; }

private:
    void EmitScheduledBursts(f32 prev_time, f32 next_time, core::Xoshiro256PlusPlus& rng,
                             std::vector<GpuParticle>& dst) noexcept;
    void EmitContinuous(f32 dt, core::Xoshiro256PlusPlus& rng, std::vector<GpuParticle>& dst) noexcept;
    void EmitCount(u32 count, core::Xoshiro256PlusPlus& rng, std::vector<GpuParticle>& dst) noexcept;
    void SyncSoaAndArgs() noexcept;

    std::array<std::vector<GpuParticle>, kGpuParticleBufferCount> m_buffers{};
    GpuParticleSoa m_soa{};
    GpuEmitterPreset m_preset{};
    GpuDrawIndirectArgs m_draw_args{};
    GpuDispatchIndirectArgs m_dispatch_args{};
    Vec3 m_socket_pos{0.0f};
    Vec3 m_socket_dir{0.0f, 1.0f, 0.0f};
    usize m_capacity = 0u;
    u32 m_read_index = 0u;
    u32 m_live_count = 0u;
    u32 m_collision_count = 0u;
    u32 m_pending_burst = 0u;
    f32 m_spawn_accum = 0.0f;
    f32 m_emitter_time = 0.0f;
    std::array<u32, kMaxEmitterBursts> m_burst_fired_count{};
};

} // namespace client
