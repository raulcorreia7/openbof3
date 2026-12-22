#pragma once

// Data-oriented Structure-of-Arrays (SoA) particle pool with deterministic RNG emission
// and zero steady-state heap allocation.

#include <engine/base/color.hpp>
#include <engine/base/math.hpp>
#include <engine/base/rng.hpp>
#include <engine/base/scalars.hpp>
#include <engine/client/frame_graph.hpp>

#include <vector>

namespace client {

using namespace core;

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

    [[nodiscard]] bool spawn(Vec3 position, Vec3 velocity, f32 max_life, f32 size_start, f32 size_end,
                             LinearColor color, f32 emissive, u32 texture_slot) noexcept;

    [[nodiscard]] u32 emit_from_config(Vec3 origin, u32 count, const EmitterConfig& cfg,
                                       core::Xoshiro256PlusPlus& rng) noexcept;

    // Advances simulation with Euler integration, drag, gravity, size/color/emissive curves,
    // O(1) swap-and-pop dead compaction, and continuous spawn_rate emission from origin.
    void simulate(f32 dt, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept;
    void simulate(f32 dt, Vec3 origin, const EmitterConfig& cfg, core::Xoshiro256PlusPlus& rng) noexcept;

    // Emits depth-sorted billboard instances into `out` (zero allocation once `out` is reserved).
    void emit_billboards(const Vec3& camera_pos, std::vector<SpriteInstance>& out) const;

    [[nodiscard]] usize live_count() const noexcept { return live_count_; }
    [[nodiscard]] usize capacity() const noexcept { return capacity_; }

    [[nodiscard]] Span<const f32> pos_x() const noexcept { return Span<const f32>{pos_x_}.first(live_count_); }
    [[nodiscard]] Span<const f32> pos_y() const noexcept { return Span<const f32>{pos_y_}.first(live_count_); }
    [[nodiscard]] Span<const f32> pos_z() const noexcept { return Span<const f32>{pos_z_}.first(live_count_); }
    [[nodiscard]] Span<const f32> vel_x() const noexcept { return Span<const f32>{vel_x_}.first(live_count_); }
    [[nodiscard]] Span<const f32> vel_y() const noexcept { return Span<const f32>{vel_y_}.first(live_count_); }
    [[nodiscard]] Span<const f32> vel_z() const noexcept { return Span<const f32>{vel_z_}.first(live_count_); }
    [[nodiscard]] Span<const f32> age() const noexcept { return Span<const f32>{age_}.first(live_count_); }
    [[nodiscard]] Span<const f32> size_curr() const noexcept { return Span<const f32>{size_curr_}.first(live_count_); }
    [[nodiscard]] Span<const f32> color_r() const noexcept { return Span<const f32>{color_r_}.first(live_count_); }
    [[nodiscard]] Span<const f32> color_g() const noexcept { return Span<const f32>{color_g_}.first(live_count_); }
    [[nodiscard]] Span<const f32> color_b() const noexcept { return Span<const f32>{color_b_}.first(live_count_); }
    [[nodiscard]] Span<const f32> color_a() const noexcept { return Span<const f32>{color_a_}.first(live_count_); }
    [[nodiscard]] Span<const f32> emissive() const noexcept { return Span<const f32>{emissive_}.first(live_count_); }
    [[nodiscard]] Span<const u32> texture_slot() const noexcept {
        return Span<const u32>{texture_slot_}.first(live_count_);
    }

private:
    void swap_and_pop(usize index) noexcept;

    std::vector<f32> pos_x_;
    std::vector<f32> pos_y_;
    std::vector<f32> pos_z_;
    std::vector<f32> vel_x_;
    std::vector<f32> vel_y_;
    std::vector<f32> vel_z_;
    std::vector<f32> age_;
    std::vector<f32> inv_max_life_;
    std::vector<f32> size_start_;
    std::vector<f32> size_end_;
    std::vector<f32> size_curr_;
    std::vector<f32> color_r_;
    std::vector<f32> color_g_;
    std::vector<f32> color_b_;
    std::vector<f32> color_a_;
    std::vector<f32> emissive_;
    std::vector<u32> texture_slot_;

    usize live_count_ = 0u;
    usize capacity_ = 0u;
    f32 spawn_accum_ = 0.0f;
};

} // namespace client
