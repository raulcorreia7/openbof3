#pragma once

// Data-oriented Structure-of-Arrays (SoA) particle pool with deterministic RNG emission
// and zero steady-state heap allocation.

#include <engine/client/frame_graph.hpp>
#include <engine/core/color.hpp>
#include <engine/core/math.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/scalars.hpp>

#include <vector>

namespace client {

using core::f32;
using core::Span;
using core::u32;
using core::u8;
using core::usize;
using core::Vec3;
using core::Xoshiro256PlusPlus;

enum class EmitterShape : u8 {
    Point = 0,
    Sphere,
    Cone,
    Box,
};

enum class GradientSpace : u8 {
    Linear = 0,
    Oklab,
};

inline constexpr f32 kDefaultParticleLifeMin = 0.5f;
inline constexpr f32 kDefaultParticleLifeMax = 1.0f;
inline constexpr f32 kDefaultParticleSpeedMin = 1.0f;
inline constexpr f32 kDefaultParticleSpeedMax = 3.0f;
inline constexpr f32 kDefaultParticleSizeStart = 1.0f;
inline constexpr f32 kDefaultParticleGravityY = -9.81f;
inline constexpr f32 kDefaultEmitterHalfExtent = 0.5f;
inline constexpr f32 kDefaultConeHalfAngleRad = 0.5f;

struct EmitterConfig {
    f32 spawn_rate = 0.0f;
    u32 burst_count = 0u;
    f32 life_min = kDefaultParticleLifeMin;
    f32 life_max = kDefaultParticleLifeMax;
    f32 speed_min = kDefaultParticleSpeedMin;
    f32 speed_max = kDefaultParticleSpeedMax;
    f32 size_start = kDefaultParticleSizeStart;
    f32 size_end = 0.0f;
    Vec3 gravity{0.0f, kDefaultParticleGravityY, 0.0f};
    f32 drag = 0.0f;
    LinearColor start_color = kWhite;
    LinearColor end_color = kTransparent;
    GradientSpace gradient_space = GradientSpace::Oklab;
    f32 emissive_start = 0.0f;
    f32 emissive_end = 0.0f;
    EmitterShape shape = EmitterShape::Point;
    Vec3 shape_extents{kDefaultEmitterHalfExtent, kDefaultEmitterHalfExtent, kDefaultEmitterHalfExtent};
    f32 cone_half_angle_rad = kDefaultConeHalfAngleRad;
    u32 bindless_texture = 0u;
};

class ParticlePool {
public:
    ParticlePool() = default;

    // Pre-allocates contiguous SoA storage for `capacity` live particles.
    // Zero artificial cap; caller selects any capacity.
    void reserve(usize capacity);

    void clear() noexcept;

    [[nodiscard]] bool Spawn(Vec3 position, Vec3 velocity, f32 max_life, f32 size_start, f32 size_end,
                             LinearColor color, f32 emissive, u32 texture_slot) noexcept;

    [[nodiscard]] u32 EmitFromConfig(Vec3 origin, u32 count, const EmitterConfig& cfg,
                                     core::Xoshiro256PlusPlus& rng) noexcept;

    // Advances simulation with Euler integration, drag, gravity, size/color/emissive curves,
    // O(1) swap-and-pop dead compaction, and continuous spawn_rate emission from origin.
    void Simulate(f32 dt, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept;
    void Simulate(f32 dt, Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept;

    // Emits depth-sorted billboard instances into `out` (zero allocation once `out` is reserved).
    void EmitBillboards(const Vec3& camera_pos, std::vector<SpriteInstance>& out) const;

    [[nodiscard]] usize LiveCount() const noexcept { return m_live_count; }
    [[nodiscard]] usize capacity() const noexcept { return m_capacity; }

    [[nodiscard]] Span<const f32> PosX() const noexcept { return Span<const f32>{m_pos_x}.first(m_live_count); }
    [[nodiscard]] Span<const f32> PosY() const noexcept { return Span<const f32>{m_pos_y}.first(m_live_count); }
    [[nodiscard]] Span<const f32> PosZ() const noexcept { return Span<const f32>{m_pos_z}.first(m_live_count); }
    [[nodiscard]] Span<const f32> VelX() const noexcept { return Span<const f32>{m_vel_x}.first(m_live_count); }
    [[nodiscard]] Span<const f32> VelY() const noexcept { return Span<const f32>{m_vel_y}.first(m_live_count); }
    [[nodiscard]] Span<const f32> VelZ() const noexcept { return Span<const f32>{m_vel_z}.first(m_live_count); }
    [[nodiscard]] Span<const f32> Age() const noexcept { return Span<const f32>{m_age}.first(m_live_count); }
    [[nodiscard]] Span<const f32> SizeCurr() const noexcept { return Span<const f32>{m_size_curr}.first(m_live_count); }
    [[nodiscard]] Span<const f32> ColorR() const noexcept { return Span<const f32>{m_color_r}.first(m_live_count); }
    [[nodiscard]] Span<const f32> ColorG() const noexcept { return Span<const f32>{m_color_g}.first(m_live_count); }
    [[nodiscard]] Span<const f32> ColorB() const noexcept { return Span<const f32>{m_color_b}.first(m_live_count); }
    [[nodiscard]] Span<const f32> ColorA() const noexcept { return Span<const f32>{m_color_a}.first(m_live_count); }
    [[nodiscard]] Span<const f32> Emissive() const noexcept { return Span<const f32>{m_emissive}.first(m_live_count); }
    [[nodiscard]] Span<const u32> TextureSlot() const noexcept {
        return Span<const u32>{m_texture_slot}.first(m_live_count);
    }

private:
    void SwapAndPop(usize index) noexcept;

    std::vector<f32> m_pos_x;
    std::vector<f32> m_pos_y;
    std::vector<f32> m_pos_z;
    std::vector<f32> m_vel_x;
    std::vector<f32> m_vel_y;
    std::vector<f32> m_vel_z;
    std::vector<f32> m_age;
    std::vector<f32> m_inv_max_life;
    std::vector<f32> m_size_start;
    std::vector<f32> m_size_end;
    std::vector<f32> m_size_curr;
    std::vector<f32> m_color_r;
    std::vector<f32> m_color_g;
    std::vector<f32> m_color_b;
    std::vector<f32> m_color_a;
    std::vector<f32> m_emissive;
    std::vector<u32> m_texture_slot;

    usize m_live_count = 0u;
    usize m_capacity = 0u;
    f32 m_spawn_accum = 0.0f;
};

} // namespace client
