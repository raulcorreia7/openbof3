#pragma once

#include <engine/core/scalars.hpp>
#include <engine/vfx/flags.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace vfx {

using core::f32;
using core::f64;
using core::i16;
using core::i32;
using core::i64;
using core::i8;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr i32 kQ16One = 1 << 16;
inline constexpr i32 kQ8One = 1 << 8;
inline constexpr i32 kQ12One = 1 << 12;
inline constexpr i32 kQ15One = 32767;
inline constexpr u32 kFixedTickHz = 60u;
inline constexpr f32 kFixedDtSec = 1.0f / 60.0f;
inline constexpr f32 kMaxFrameDtSec = 0.25f;
inline constexpr u32 kMaxCatchUpSubsteps = 4u;
inline constexpr usize kSinLutSize = 1024u;
inline constexpr usize kSinLutMask = kSinLutSize - 1u;

struct QVec3 {
    i32 x = 0;
    i32 y = 0;
    i32 z = 0;
};

struct QVel3 {
    i16 x = 0;
    i16 y = 0;
    i16 z = 0;
};

struct FVec3 {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
};

[[nodiscard]] constexpr i32 ToQ16(f32 v) noexcept {
    const f32 c = std::clamp(v, -32767.0f, 32767.0f);
    return static_cast<i32>(c * static_cast<f32>(kQ16One));
}

[[nodiscard]] constexpr f32 FromQ16(i32 q) noexcept {
    return static_cast<f32>(q) * (1.0f / static_cast<f32>(kQ16One));
}

[[nodiscard]] constexpr i16 ToQ8(f32 v) noexcept {
    const f32 c = std::clamp(v, -127.0f, 127.0f);
    return static_cast<i16>(c * static_cast<f32>(kQ8One));
}

[[nodiscard]] constexpr f32 FromQ8(i16 q) noexcept {
    return static_cast<f32>(q) * (1.0f / static_cast<f32>(kQ8One));
}

[[nodiscard]] constexpr i16 ToQ12(f32 v) noexcept {
    const f32 c = std::clamp(v, -7.99f, 7.99f);
    return static_cast<i16>(c * static_cast<f32>(kQ12One));
}

[[nodiscard]] constexpr f32 FromQ12(i16 q) noexcept {
    return static_cast<f32>(q) * (1.0f / static_cast<f32>(kQ12One));
}

[[nodiscard]] constexpr i16 ClampQ16ToI16(i32 v) noexcept {
    return core::SaturateCast<i16>(v);
}

[[nodiscard]] consteval i16 EvalQ15SinEntry(usize idx) noexcept {
    // Bhaskara-refined integer-deterministic sine approximation on [0, 2*pi).
    constexpr f64 kTwoPi = 6.28318530717958647692;
    const f64 x = (static_cast<f64>(idx) / static_cast<f64>(kSinLutSize)) * kTwoPi;
    // 11-term Horner Taylor reduction to [-pi, pi] avoids non-constexpr libm on older stdlibs.
    f64 r = x;
    if (r > 3.14159265358979323846) r -= kTwoPi;
    const f64 r2 = r * r;
    f64 term = r;
    f64 sum = r;
    for (int k = 1; k <= 11; ++k) {
        term *= -r2 / static_cast<f64>((2 * k) * (2 * k + 1));
        sum += term;
    }
    const f64 scaled = sum * static_cast<f64>(kQ15One);
    const i32 rounded = static_cast<i32>(scaled >= 0.0 ? (scaled + 0.5) : (scaled - 0.5));
    return static_cast<i16>(std::clamp(rounded, -kQ15One, kQ15One));
}

inline constexpr std::array<i16, kSinLutSize> kSinLutQ15 = []() consteval {
    std::array<i16, kSinLutSize> lut{};
    usize i = 0u;
    while (i < kSinLutSize) {
        lut[i] = EvalQ15SinEntry(i);
        ++i;
    }
    return lut;
}();

[[nodiscard]] constexpr i16 SinQ15(u32 angle_idx) noexcept {
    return kSinLutQ15[static_cast<usize>(angle_idx) & kSinLutMask];
}

[[nodiscard]] constexpr i16 CosQ15(u32 angle_idx) noexcept {
    return kSinLutQ15[(static_cast<usize>(angle_idx) + (kSinLutSize / 4u)) & kSinLutMask];
}

[[nodiscard]] constexpr u32 HashU32(u32 x) noexcept {
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

[[nodiscard]] constexpr u32 SpawnKeyHash(u32 effect_salt, u16 emitter_slot, u32 tick, u32 spawn_ordinal) noexcept {
    u32 h = effect_salt ^ 0x9E3779B9u;
    h = HashU32(h + static_cast<u32>(emitter_slot) * 0x85EBCA6Bu);
    h = HashU32(h ^ (tick * 0xC2B2AE35u));
    h = HashU32(h + spawn_ordinal * 0x27D4EB2Fu);
    return h;
}

[[nodiscard]] constexpr i16 HashNoiseQ12(i32 gx, i32 gy, i32 gz, u32 seed) noexcept {
    const u32 h = HashU32(static_cast<u32>(gx) * 73856093u ^ static_cast<u32>(gy) * 19349663u ^
                          static_cast<u32>(gz) * 83492791u ^ seed);
    return static_cast<i16>(static_cast<i32>(h & 0x1FFFu) - 4096);
}

[[nodiscard]] inline u32 XxHash32(std::span<const std::byte> data, u32 seed = 0u) noexcept {
    constexpr u32 kP1 = 0x9E3779B1u;
    constexpr u32 kP2 = 0x85EBCA77u;
    constexpr u32 kP3 = 0xC2B2AE3Du;
    constexpr u32 kP4 = 0x27D4EB2Fu;
    constexpr u32 kP5 = 0x165667B1u;
    const auto rotl = [](u32 v, u32 r) noexcept -> u32 { return (v << r) | (v >> (32u - r)); };
    const auto load32 = [](const std::byte* p) noexcept -> u32 {
        return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8u) | (static_cast<u32>(p[2]) << 16u) |
               (static_cast<u32>(p[3]) << 24u);
    };
    const usize n = data.size();
    usize i = 0u;
    u32 h = 0u;
    if (n >= 16u) {
        u32 v1 = seed + kP1 + kP2;
        u32 v2 = seed + kP2;
        u32 v3 = seed;
        u32 v4 = seed - kP1;
        while (i + 16u <= n) {
            v1 = rotl(v1 + load32(data.data() + i) * kP2, 13u) * kP1;
            v2 = rotl(v2 + load32(data.data() + i + 4u) * kP2, 13u) * kP1;
            v3 = rotl(v3 + load32(data.data() + i + 8u) * kP2, 13u) * kP1;
            v4 = rotl(v4 + load32(data.data() + i + 12u) * kP2, 13u) * kP1;
            i += 16u;
        }
        h = rotl(v1, 1u) + rotl(v2, 7u) + rotl(v3, 12u) + rotl(v4, 18u);
    } else {
        h = seed + kP5;
    }
    h += static_cast<u32>(n);
    while (i + 4u <= n) {
        h = rotl(h + load32(data.data() + i) * kP3, 17u) * kP4;
        i += 4u;
    }
    while (i < n) {
        h = rotl(h + static_cast<u32>(data[i]) * kP5, 11u) * kP1;
        ++i;
    }
    h ^= h >> 15u;
    h *= kP2;
    h ^= h >> 13u;
    h *= kP3;
    h ^= h >> 16u;
    return h;
}

enum class QualityPreset : u8 {
    Vanilla = 0,
    Classic = 1,
    Modern = 2,
    Diorama = 3,
};

enum class HardwareTier : u8 {
    TierA = 0,
    TierB = 1,
};

enum class ParticleKind : u8 {
    Dust = 0,
    Spark = 1,
    Ember = 2,
    Smoke = 3,
    Droplet = 4,
    Splash = 5,
    Shard = 6,
    Leaf = 7,
    Snow = 8,
    Rain = 9,
    Glint = 10,
    Ring = 11,
    Beam = 12,
    Flame = 13,
    Mist = 14,
    Sigil = 15,
};

enum class ParticleState : u8 {
    Dead = 0,
    Airborne = 1,
    Sliding = 2,
    Resting = 3,
    Waterborne = 4,
    Embedded = 5,
};

enum class ParticleTrait : u16 {
    None = 0u,
    Collides = 1u << 0u,
    AffectedByFluid = 1u << 1u,
    AffectedByCurl = 1u << 2u,
    VelocityAligned = 1u << 3u,
    Emissive = 1u << 4u,
    CastsLight = 1u << 5u,
    SpawnsDecal = 1u << 6u,
    SoftFade = 1u << 7u,
    CrispFullRes = 1u << 8u,
};
template <> inline constexpr bool kEnableBitmaskFlags<ParticleTrait> = true;

enum class VfxCapability : u32 {
    None = 0u,
    CpuSim = 1u << 0u,
    GpuIndirect = 1u << 1u,
    FluidGrid = 1u << 2u,
    RippleGrid = 1u << 3u,
    DynamicLights = 1u << 4u,
    Decals = 1u << 5u,
    Ribbons = 1u << 6u,
    Distortion = 1u << 7u,
    ShockwaveLens = 1u << 8u,
    HeroSdf = 1u << 9u,
    SixWayLighting = 1u << 10u,
    HalfResComposite = 1u << 11u,
    ReducedMotion = 1u << 12u,
};
template <> inline constexpr bool kEnableBitmaskFlags<VfxCapability> = true;

enum class SurfaceId : u8 {
    Stone = 0,
    Wood = 1,
    DirtGrass = 2,
    Water = 3,
    Crystal = 4,
    Metal = 5,
    IceSnow = 6,
    Lava = 7,
    Count = 8,
};

enum class SurfaceMask : u16 {
    None = 0u,
    Solid = 1u << 0u,
    Water = 1u << 1u,
    Lava = 1u << 2u,
    Porous = 1u << 3u,
    Reflective = 1u << 4u,
    Slippery = 1u << 5u,
    Emissive = 1u << 6u,
    SceneSurface = 1u << 7u,
};
template <> inline constexpr bool kEnableBitmaskFlags<SurfaceMask> = true;

enum class PhaseRule : u8 {
    None = 0u,
    Telegraph = 1u << 0u,
    Launch = 1u << 1u,
    Travel = 1u << 2u,
    Impact = 1u << 3u,
    Residual = 1u << 4u,
    Dissipate = 1u << 5u,
};
template <> inline constexpr bool kEnableBitmaskFlags<PhaseRule> = true;

enum class SpellPhase : u8 {
    Idle = 0,
    Telegraph = 1,
    Launch = 2,
    Travel = 3,
    Impact = 4,
    Residual = 5,
    Dissipate = 6,
};

enum class ForceKind : u8 {
    Directional = 0,
    RadialBlast = 1,
    Vortex = 2,
    MovingWake = 3,
    SlashArc = 4,
    Footstep = 5,
    WingBeat = 6,
    Gust = 7,
};

enum class BlendClass : u8 {
    Premultiplied = 0,
    CrispSpark = 1,
    Distortion = 2,
    Decal = 3,
};

enum class AuraBit : u16 {
    None = 0u,
    Active = 1u << 0u,
    Transform = 1u << 1u,
    Ward = 1u << 2u,
    Stance = 1u << 3u,
    StatBuff = 1u << 4u,
    Poison = 1u << 5u,
    Curse = 1u << 6u,
    ReducedMotion = 1u << 7u,
};
template <> inline constexpr bool kEnableBitmaskFlags<AuraBit> = true;

enum class SimIsa : u8 {
    Auto = 0,
    Scalar = 1,
    Sse2 = 2,
    Avx2 = 3,
    Neon = 4,
    Wasm128 = 5,
};

struct alignas(16) EmitterDesc {
    u32 id = 0u;
    u16 kind = 0u;
    u16 max_live = 64u;
    FVec3 origin{};
    f32 spawn_radius = 0.0f;
    FVec3 initial_vel{};
    f32 vel_spread = 0.0f;
    u32 rate_q8 = 0u;
    u32 burst_count = 0u;
    u16 life_ticks_min = 30u;
    u16 life_ticks_max = 60u;
    f32 size_min = 0.1f;
    f32 size_max = 0.4f;
    f32 gravity = -9.8f;
    f32 buoyancy = 0.0f;
    f32 drag = 0.6f;
    u32 color_start = 0xFFFFFFFFu;
    u32 color_end = 0xFFFFFFFFu;
    u16 material_slot = 0u;
    u16 mesh_slot = 0u;
    u16 light_slot = 0u;
    u16 collision_mask = 0xFFFFu;
    u16 traits = 0u;
    u16 emissive_q8 = 0u;
    u32 reserved[6]{};
};

struct alignas(16) FieldDesc {
    u8 kind = 0u;
    u8 active = 1u;
    u16 fluid_grid_slot = 0u;
    FVec3 min_bound{};
    f32 strength = 0.0f;
    FVec3 max_bound{};
    f32 falloff = 1.0f;
    FVec3 vector{};
    f32 noise_freq = 0.5f;
    u32 reserved[3]{};
};

struct alignas(16) FluidGridDesc {
    u16 width = 128u;
    u16 height = 128u;
    u16 depth_slices = 1u;
    u16 diffuse_iters = 5u;
    u16 project_iters = 10u;
    u16 flags = 0u;
    f32 cell_size_m = 0.25f;
    f32 damping = 1.0f;
    f32 max_speed_mps = 16.0f;
    f32 curl_amp = 0.4f;
    f32 ripple_c = 1.2f;
    f32 ripple_damp = 1.8f;
    u32 reserved[3]{};
};

struct alignas(16) CollisionDesc {
    u16 height_w = 0u;
    u16 height_h = 0u;
    u16 occ_w = 0u;
    u16 occ_h = 0u;
    FVec3 origin{};
    f32 cell_size = 1.0f;
    f32 restitution = 0.2f;
    f32 friction = 0.6f;
    u16 max_substeps = 8u;
    u16 flags = 0u;
    std::array<u8, 16u> material_slots{};
    u32 reserved[2]{};
};

struct alignas(16) LightDesc {
    FVec3 pos{};
    f32 radius = 2.0f;
    u32 rgb = 0xFFFFFFFFu;
    f32 intensity = 1.0f;
    u16 emitter_slot = 0u;
    u16 decay_ms = 120u;
    u32 light_id = 0u;
};

struct alignas(16) MaterialDesc {
    u16 atlas_slot = 0u;
    u16 mesh_slot = 0u;
    u8 blend_class = 0u;
    u8 lighting_mode = 0u;
    u16 cutout_mask_slot = 0u;
    f32 uv_rect[4]{0.0f, 0.0f, 1.0f, 1.0f};
    f32 soft_dist_m = 0.5f;
    f32 hg_g0 = 0.65f;
    f32 hg_g1 = -0.15f;
    f32 hg_weight = 0.35f;
    u32 emissive_ramp[4]{};
    u32 reserved[2]{};
};

struct alignas(16) EffectDesc {
    u32 id = 0u;
    u32 seed_salt = 0u;
    u16 emitter_count = 0u;
    u16 field_count = 0u;
    u16 material_slots[4]{};
    u16 light_slots[4]{};
    u16 collision_slot = 0u;
    u8 quality_hint = 2u;
    u8 flags = 0u;
    std::array<u32, 6u> phase_ticks{8u, 6u, 12u, 10u, 18u, 12u};
    f32 world_scale = 1.0f;
    f32 intensity = 1.0f;
    u32 element_ramp[5]{};
    u8 surface_hint = 0u;
    u8 occlusion_required = 1u;
    u16 reserved_u16 = 0u;
    u32 reserved[103]{};
};

static_assert(sizeof(EmitterDesc) == 128u);
static_assert(sizeof(FieldDesc) == 64u);
static_assert(sizeof(FluidGridDesc) == 48u);
static_assert(sizeof(CollisionDesc) == 64u);
static_assert(sizeof(LightDesc) == 32u);
static_assert(sizeof(MaterialDesc) == 64u);
static_assert(sizeof(EffectDesc) == 512u);

struct SurfaceHit {
    bool hit = false;
    bool water_crossing = false;
    bool from_depth = false;
    f32 height = 0.0f;
    FVec3 normal{0.0f, 1.0f, 0.0f};
    SurfaceId surface = SurfaceId::Stone;
    Flags<SurfaceMask> mask{};
};

struct DepthSample {
    bool valid = false;
    f32 linear_depth = 0.0f;
    FVec3 normal{0.0f, 1.0f, 0.0f};
};

class SceneQuery {
public:
    virtual ~SceneQuery() = default;
    [[nodiscard]] virtual SurfaceHit SampleGround(f32 x, f32 z) const noexcept = 0;
    [[nodiscard]] virtual bool IsSegmentOccluded(FVec3 a, FVec3 b, u32 max_taps) const noexcept {
        (void)a;
        (void)b;
        (void)max_taps;
        return false;
    }
    [[nodiscard]] virtual DepthSample SampleScreenDepth(f32 x, f32 y, f32 z) const noexcept {
        (void)x;
        (void)y;
        (void)z;
        return {};
    }
};

} // namespace vfx
