#pragma once

#include <engine/core/memory/arena.hpp>
#include <engine/vfx/types.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace vfx {

inline constexpr usize kBlockLanes = 8u;
inline constexpr usize kClassicMaxParticles = 1024u;
inline constexpr usize kModernMaxParticles = 4096u;
inline constexpr usize kDioramaMaxParticles = 16384u;
inline constexpr f32 kDefaultBloomThreshold = 0.92f;
inline constexpr f32 kDefaultBloomSoftKnee = 0.25f;
inline constexpr f32 kMaxRedShare = 0.72f;
inline constexpr f32 kMaxChannelU8 = 243.0f / 255.0f;
inline constexpr f32 kMinRimU8 = 17.0f / 255.0f;
inline constexpr f32 kMaxFlashArea = 0.20f;
inline constexpr usize kMaxFlashesPerSec = 3u;

// 384 B AoSoA-8 hot state (48 B/lane, six 64 B cache lines, contiguous loads only).
struct alignas(64) ParticleBlock8 {
    i32 pos_x[kBlockLanes]{};
    i32 pos_y[kBlockLanes]{};
    i32 pos_z[kBlockLanes]{};
    i16 vel_x[kBlockLanes]{};
    i16 vel_y[kBlockLanes]{};
    i16 vel_z[kBlockLanes]{};
    i16 spin[kBlockLanes]{};
    u16 age[kBlockLanes]{};
    u16 life[kBlockLanes]{};
    u16 size[kBlockLanes]{};
    u16 rot[kBlockLanes]{};
    u32 color[kBlockLanes]{};
    u32 flags[kBlockLanes]{};
    u16 seed[kBlockLanes]{};
    u16 emitter_slot[kBlockLanes]{};
    i16 prev_dx[kBlockLanes]{};
    i16 prev_dy[kBlockLanes]{};
    i16 prev_dz[kBlockLanes]{};
    u16 aux[kBlockLanes]{};
};

// 16 B cold render attribute per slot.
struct RenderAttr {
    i16 prev_vx = 0;
    i16 prev_vy = 0;
    i16 prev_vz = 0;
    u16 material_slot = 0u;
    u16 mesh_index = 0u;
    u16 soft_dist = 0u;
    u16 flipbook_phase = 0u;
    u16 contact_cooldown = 0u;
};

// 32 B compacted GPU per-instance vertex attribute (zero vertex storage buffers).
struct GpuInstance {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    u16 uv0 = 0u;
    u16 uv1 = 0u;
    u16 uv2 = 65535u;
    u16 uv3 = 65535u;
    u16 size_x = 0u;
    u16 size_y = 0u;
    u16 rot = 0u;
    u16 mesh_index = 0u;
    u32 color_rgba = 0u;
};

static_assert(sizeof(ParticleBlock8) == 384u);
static_assert(alignof(ParticleBlock8) == 64u);
static_assert(sizeof(RenderAttr) == 16u);
static_assert(sizeof(GpuInstance) == 32u);

struct SpawnParams {
    QVec3 pos{};
    QVel3 vel{};
    i16 spin = 0;
    u16 life_ticks = 60u;
    u16 size_unorm = 16384u;
    u16 rot_unorm = 0u;
    u32 color_rgba = 0xFFFFFFFFu;
    u16 aux_unorm = 0u;
    u16 emitter_slot = 0u;
    u16 material_slot = 0u;
    u16 mesh_index = 0u;
    u16 soft_dist = 8192u;
    u32 effect_salt = 0u;
    u32 spawn_ordinal = 0u;
    ParticleKind kind = ParticleKind::Dust;
    Flags<ParticleTrait> traits{ParticleTrait::Collides | ParticleTrait::AffectedByFluid | ParticleTrait::SoftFade};
};

struct Oklch {
    f32 l = 0.0f;
    f32 c = 0.0f;
    f32 h_deg = 0.0f;
};

struct ElementRamp {
    std::array<Oklch, 5u> stages{};
};

struct PremulSample {
    f32 r = 0.0f;
    f32 g = 0.0f;
    f32 b = 0.0f;
    f32 a = 0.0f;
};

struct StepEnv {
    i16 wind_x_q8 = 0;
    i16 wind_y_q8 = 0;
    i16 wind_z_q8 = 0;
    i16 gravity_y_q8 = -2509; // -9.8 m/s^2 in Q8.8
    i16 drag_q12 = 41;        // ~0.01/tick
    i16 curl_amp_q8 = 0;
    u32 tick = 0u;
    SimIsa isa = SimIsa::Auto;
};

struct SortSplit {
    usize large_count = 0u;
    usize crisp_count = 0u;
};

[[nodiscard]] constexpr u32 PackParticleFlags(ParticleKind kind, ParticleState state, Flags<ParticleTrait> traits,
                                              u8 mesh_family = 0u, u8 emitter_traits = 0u) noexcept {
    return (static_cast<u32>(kind) & 0x0Fu) | ((static_cast<u32>(state) & 0x07u) << 4u) |
           ((static_cast<u32>(traits.Raw()) & 0x1FFu) << 7u) | (static_cast<u32>(mesh_family) << 16u) |
           (static_cast<u32>(emitter_traits) << 24u);
}

[[nodiscard]] constexpr ParticleKind UnpackKind(u32 flags) noexcept {
    return static_cast<ParticleKind>(flags & 0x0Fu);
}

[[nodiscard]] constexpr ParticleState UnpackState(u32 flags) noexcept {
    return static_cast<ParticleState>((flags >> 4u) & 0x07u);
}

[[nodiscard]] constexpr Flags<ParticleTrait> UnpackTraits(u32 flags) noexcept {
    return Flags<ParticleTrait>{static_cast<u16>((flags >> 7u) & 0x1FFu)};
}

[[nodiscard]] constexpr u32 SetPackedState(u32 flags, ParticleState state) noexcept {
    return (flags & ~(0x07u << 4u)) | ((static_cast<u32>(state) & 0x07u) << 4u);
}

[[nodiscard]] bool IsIsaSupported(SimIsa isa) noexcept;
[[nodiscard]] SimIsa ResolveActiveSimIsa() noexcept;
[[nodiscard]] const char* SimIsaName(SimIsa isa) noexcept;

[[nodiscard]] f32 BeerLambertFade(f32 linear_depth_m, f32 soft_width_m) noexcept;
[[nodiscard]] PremulSample PackPremultiplied(FVec3 emission, FVec3 body_rgb, f32 alpha) noexcept;
[[nodiscard]] f32 DualLobeHenyeyGreenstein(f32 cos_theta, f32 g0, f32 g1, f32 weight) noexcept;
[[nodiscard]] f32 BloomExcessSoftKnee(f32 luminance, f32 threshold = kDefaultBloomThreshold,
                                      f32 soft_knee = kDefaultBloomSoftKnee) noexcept;

[[nodiscard]] Oklch LinearRgbToOklch(FVec3 rgb) noexcept;
[[nodiscard]] FVec3 OklchToLinearRgb(Oklch lch) noexcept;
[[nodiscard]] FVec3 ToneMapOklchPreserveHue(FVec3 hdr_rgb) noexcept;
[[nodiscard]] f32 HueDeltaDeg(f32 a_deg, f32 b_deg) noexcept;
[[nodiscard]] f32 RedShare(FVec3 rgb) noexcept;
[[nodiscard]] bool CheckContrastRatio(FVec3 a, FVec3 b, f32 min_ratio) noexcept;

class FlashGovernor {
public:
    struct Request {
        f64 wall_clock_sec = 0.0;
        f32 area_ratio = 0.0f;
        f32 intensity = 0.0f;
        FVec3 color{1.0f, 1.0f, 1.0f};
        bool reduced_motion = false;
    };

    struct Decision {
        bool allowed = false;
        f32 clamped_area = 0.0f;
        f32 clamped_intensity = 0.0f;
        u32 window_count = 0u;
    };

    [[nodiscard]] Decision Evaluate(const Request& req) noexcept;
    void Reset() noexcept;

private:
    std::array<f64, kMaxFlashesPerSec> m_times{};
    usize m_count = 0u;
};

class ParticlePool {
public:
    ParticlePool() noexcept = default;
    void Init(usize max_particles) noexcept;
    void InitForPreset(QualityPreset preset) noexcept;
    void Clear() noexcept;
    void ResetEpoch() noexcept;

    [[nodiscard]] usize Capacity() const noexcept { return m_capacity; }
    [[nodiscard]] usize LiveCount() const noexcept { return m_live_count; }
    [[nodiscard]] u32 Tick() const noexcept { return m_tick; }
    [[nodiscard]] u32 Epoch() const noexcept { return m_epoch; }

    u32 Spawn(const SpawnParams& params) noexcept;
    usize StepFrame(f32 frame_dt_sec, const StepEnv& env) noexcept;
    void StepFixedTick(const StepEnv& env) noexcept;
    [[nodiscard]] f32 InterpolationAlpha() const noexcept { return m_accum_sec / kFixedDtSec; }

    // Clamped cubic Hermite evaluation for 60/120/144/240+ Hz interpolation.
    [[nodiscard]] FVec3 InterpolatedPos(u32 slot, f32 alpha) const noexcept;
    [[nodiscard]] SortSplit BuildSortedInstances(FVec3 camera_pos, FVec3 camera_fwd, f32 focal_px, f32 crisp_px_limit,
                                                 std::span<GpuInstance> out_instances, std::span<u32> scratch_slots,
                                                 std::span<f32> scratch_depth) const noexcept;

    // Bit-exact sorted multiset digest keyed by deterministic spawn seed.
    [[nodiscard]] u32 DeterministicDigest(std::span<u32> scratch_indices) const noexcept;

    [[nodiscard]] ParticleBlock8& Block(usize idx) noexcept { return m_blocks[idx]; }
    [[nodiscard]] const ParticleBlock8& Block(usize idx) const noexcept { return m_blocks[idx]; }
    [[nodiscard]] usize BlockCount() const noexcept { return m_blocks.size(); }
    [[nodiscard]] RenderAttr& Attr(u32 slot) noexcept { return m_attrs[slot]; }
    [[nodiscard]] const RenderAttr& Attr(u32 slot) const noexcept { return m_attrs[slot]; }
    [[nodiscard]] std::span<const u32> AliveSlots() const noexcept {
        return std::span<const u32>{m_alive_a.data(), m_live_count};
    }

    void KillSlot(u32 slot) noexcept;
    void CompactAliveList() noexcept;

private:
    std::vector<ParticleBlock8> m_blocks{};
    std::vector<RenderAttr> m_attrs{};
    std::vector<u32> m_dead{};
    std::vector<u32> m_alive_a{};
    std::vector<u32> m_alive_b{};
    usize m_capacity = 0u;
    usize m_dead_top = 0u;
    usize m_live_count = 0u;
    u32 m_tick = 0u;
    u32 m_epoch = 1u;
    f32 m_accum_sec = 0.0f;
};

} // namespace vfx
