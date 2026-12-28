#pragma once

// Zero-allocation fixed SOA weather particle pool, Oklab color grading,
// depth-ordered billboard vertex emission, dynamic particle lights, and TOML preset parsing.

#include <engine/core/math.hpp>
#include <engine/core/quad_geometry.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <limits>
#include <numbers>
#include <type_traits>

namespace client {

using core::f32;
using core::f64;
using core::i32;
using core::isize;
using core::MutSpan;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u16;
using core::u32;
using core::u8;
using core::usize;
using core::Vec2;
using core::Vec3;
using core::Vec4;

inline constexpr usize kMaxWeatherParticles = 1024u;
inline constexpr usize kMaxWeatherParticleLights = 8u;
inline constexpr usize kVerticesPerWeatherParticle = core::kQuadVertexCount;
inline constexpr usize kIndicesPerWeatherParticle = core::kQuadTriangleIndexCount;
inline constexpr usize kWeatherAreaSlotCount = 512u;
inline constexpr usize kWeatherPresetCount = 11u;
inline constexpr usize kParticleKindCount = 28u;
inline constexpr u32 kDefaultWeatherSeed = 0x9E3779B9u;
inline constexpr u32 kInitialParticleLightId = 0x70000000u;
inline constexpr u32 kDefaultWhiteRgb = 0xFFFFFFu;
inline constexpr f32 kDefaultWeatherViewW = 320.0f;
inline constexpr f32 kDefaultWeatherViewH = 240.0f;
inline constexpr usize kDefaultParticleEmitCount = 8u;
inline constexpr f32 kDefaultEmitSpreadX = 0.12f;
inline constexpr f32 kDefaultEmitSpreadY = 0.08f;
inline constexpr f32 kDefaultEmitSpeed = 0.25f;
inline constexpr f32 kDefaultEmitLifeSec = 1.2f;
inline constexpr f32 kDefaultParticleLightRadius = 32.0f;
inline constexpr f32 kPiRad = std::numbers::pi_v<f32>;

static_assert(kMaxWeatherParticles * kVerticesPerWeatherParticle <= std::numeric_limits<u16>::max(),
              "Weather particle vertex indices must fit in u16");

enum class WeatherPreset : u8 {
    Clear = 0,
    Rain = 1,
    Storm = 2,
    Snow = 3,
    Blizzard = 4,
    Dust = 5,
    Fireflies = 6,
    Embers = 7,
    Sandstorm = 8,
    Crystal = 9,
    Leaves = 10,
};

enum class ParticleKind : u8 {
    Rain = 0,
    RainSplash = 1,
    Snow = 2,
    Firefly = 3,
    Ember = 4,
    DesertSand = 5,
    CrystalSparkle = 6,
    LeafPetal = 7,
    FlameCinder = 8,
    IceShard = 9,
    ArcaneSpark = 10,
    HolyMote = 11,
    AuraMote = 12,
    ShimmerGlint = 13,
    LightBeam = 14,
    StarGlimmer = 15,
    SlashArc = 16,
    ImpactRing = 17,
    ClawRend = 18,
    LightningBolt = 19,
    VenomBubble = 20,
    VoidWisp = 21,
    RockDebris = 22,
    WaterDroplet = 23,
    SacredSigil = 24,
    StatusSpiral = 25,
    SoundWave = 26,
    ShieldHex = 27,
};

enum class ParticleLayer : u8 {
    Effect = 0,      // Background/midground effect layer behind foreground UI.
    EffectFront = 1, // Foreground weather/accent layer behind HUD.
};

enum class LightSpace : u8 {
    Screen = 0,
    World = 1,
    Actor = 2,
};

struct WeatherConfig {
    WeatherPreset preset = WeatherPreset::Clear;
    f32 intensity = 0.0f; // [0.0, 2.0]
    f32 wind_x = 0.0f;    // normalized viewport units/sec
    f32 wind_y = 0.0f;
    u32 tint_rgb = kDefaultWhiteRgb;
    f32 light_gain = 1.0f; // emissive spark light multiplier
    bool enabled = false;
};

struct WeatherPresetTable {
    WeatherConfig global{};
    std::array<Opt<WeatherConfig>, kWeatherAreaSlotCount> area_overrides{};
    u32 schema = 1u;
};

struct ParticleEmitParams {
    ParticleKind kind = ParticleKind::Ember;
    ParticleLayer layer = ParticleLayer::Effect;
    usize count = kDefaultParticleEmitCount;
    f32 origin_x = 0.5f; // [0.0, 1.0] normalized viewport space
    f32 origin_y = 0.5f;
    f32 spread_x = kDefaultEmitSpreadX;
    f32 spread_y = kDefaultEmitSpreadY;
    f32 speed = kDefaultEmitSpeed;
    f32 size = 1.0f;
    f32 life_sec = kDefaultEmitLifeSec;
    f32 emissive = 0.0f;
    u32 color_rgb = kDefaultWhiteRgb;
    u32 end_color_rgb = 0u; // 0 keeps color_rgb; nonzero blends in Oklab
    f32 alpha_scale = 1.0f; // [0.1, 1.5] opacity multiplier
    f32 dir_angle_rad = 0.0f;
    f32 cone_half_angle_rad = kPiRad; // < pi emits directional cone around dir_angle_rad
    f32 gravity = 0.0f;               // normalized viewport-Y accel/sec^2 (+down, -up)
    f32 drag = 0.0f;                  // exponential velocity damping (1/sec)
    bool velocity_aligned = false;    // rotates/stretches quad along (vx, vy)
    bool world_anchored = false;      // shifts opposite camera pan
    bool animated_lifetime = false;   // encodes normalized age in fractional vertex kind
};

struct WeatherParticleVertex {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 u = 0.0f;
    f32 v = 0.0f;
    f32 r = 1.0f;
    f32 g = 1.0f;
    f32 b = 1.0f;
    f32 a = 1.0f;
    f32 kind = 0.0f;
    f32 emissive = 0.0f;
};

struct QuadEmitSpec {
    Vec2 center{};
    Vec2 half_size{};
    Vec2 dir{1.0f, 0.0f};
    Vec3 rgb{1.0f, 1.0f, 1.0f};
    f32 alpha = 1.0f;
    f32 kind = 0.0f;
    f32 emissive = 0.0f;
};

struct ParticleLight {
    u32 id = 0u;
    LightSpace space = LightSpace::Screen;
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 view_z = 0.0f;
    f32 radius = kDefaultParticleLightRadius;
    f32 intensity = 1.0f;
    u32 color_rgb = kDefaultWhiteRgb;
    f32 flicker_amp = 0.0f;
    f32 flicker_hz = 0.0f;
    bool enabled = true;
};

struct OklabTriplet {
    f32 l = 0.0f;
    f32 a = 0.0f;
    f32 b = 0.0f;
};

// Exact Bjorn Ottosson 3x3 linear-RGB <-> LMS <-> Oklab transforms with signed cbrt
// and corrected blue-channel M coefficient (-0.7034186147f).
[[nodiscard]] Vec3 LinearRgbToLms(Vec3 linear_rgb) noexcept;
[[nodiscard]] Vec3 LmsToLinearRgb(Vec3 lms) noexcept;
[[nodiscard]] OklabTriplet LinearRgbToOklab(Vec3 linear_rgb) noexcept;
[[nodiscard]] Vec3 OklabToLinearRgb(OklabTriplet lab) noexcept;
[[nodiscard]] OklabTriplet SrgbToOklab(Vec3 srgb) noexcept;
[[nodiscard]] Vec3 OklabToSrgb(OklabTriplet lab) noexcept;
[[nodiscard]] Vec3 LerpOklabSrgb(Vec3 start_srgb, Vec3 end_srgb, f32 t) noexcept;
[[nodiscard]] u32 LerpOklabRgb24(u32 start_rgb, u32 end_rgb, f32 t) noexcept;
[[nodiscard]] Vec3 UnpackRgb24(u32 rgb) noexcept;
[[nodiscard]] u32 PackRgb24(Vec3 srgb) noexcept;

// Name lookup, defaults, and schema=1 TOML preset parser.
[[nodiscard]] Opt<WeatherPreset> FindWeatherPreset(StrView name) noexcept;
[[nodiscard]] StrView WeatherPresetName(WeatherPreset preset) noexcept;
[[nodiscard]] Opt<ParticleKind> FindParticleKind(StrView name) noexcept;
[[nodiscard]] StrView ParticleKindName(ParticleKind kind) noexcept;
[[nodiscard]] WeatherConfig MakeDefaultWeatherConfig(WeatherPreset preset, f32 intensity = 1.0f) noexcept;
[[nodiscard]] bool ParseWeatherPresetsToml(StrView text, WeatherPresetTable& out);

// Fixed-capacity SOA particle pool with zero heap allocations in steady state.
class WeatherParticlePool final {
public:
    void Seed(u32 seed) noexcept;
    void Clear() noexcept;
    void SetVanillaDisabled(bool disabled) noexcept;
    [[nodiscard]] bool IsVanillaDisabled() const noexcept { return m_vanilla_disabled; }
    void SetLogicalViewWidth(f32 width) noexcept;
    [[nodiscard]] f32 LogicalViewWidth() const noexcept { return m_logical_view_w; }
    [[nodiscard]] usize ActiveCount() const noexcept { return m_vanilla_disabled ? 0u : m_count; }
    [[nodiscard]] bool HasActiveLights() const noexcept;

    usize Emit(const ParticleEmitParams& params) noexcept;

    void Step(f32 dt_sec, WeatherPreset preset, f32 intensity = 1.0f, f32 cam_dx_norm = 0.0f,
              f32 cam_dy_norm = 0.0f) noexcept;
    void Step(f32 dt_sec, const WeatherConfig& config, f32 cam_dx_norm = 0.0f, f32 cam_dy_norm = 0.0f) noexcept;

    // Writes depth-ordered billboard quad vertices (Effect first, then EffectFront).
    // Returns vertex count (multiple of 4). Zero heap allocations.
    [[nodiscard]] usize FillParticleVertices(MutSpan<WeatherParticleVertex> out, f32 view_w, f32 view_h) const noexcept;

    // Extracts up to kMaxWeatherParticleLights brightest emissive sparks. Zero heap allocations.
    [[nodiscard]] usize FillParticleLights(MutSpan<ParticleLight> out, f32 logical_view_w = 0.0f) noexcept;

    [[nodiscard]] WeatherConfig ResolveAreaConfig(const WeatherPresetTable& table, u16 area_id) const noexcept;

private:
    struct ParticleInit {
        ParticleKind kind = ParticleKind::Ember;
        ParticleLayer layer = ParticleLayer::Effect;
        f32 px = 0.0f;
        f32 py = 0.0f;
        f32 vx = 0.0f;
        f32 vy = 0.0f;
        f32 sx = 1.0f;
        f32 sy = 1.0f;
        f32 life_sec = 1.0f;
        Vec3 start_rgb{1.0f, 1.0f, 1.0f};
        Vec3 end_rgb{-1.0f, -1.0f, -1.0f};
        f32 alpha = 1.0f;
        f32 emissive = 0.0f;
        f32 gravity = 0.0f;
        f32 drag = 0.0f;
        u8 flags = 0u;
    };

    [[nodiscard]] f32 NextFloat01() noexcept;
    [[nodiscard]] f32 NextRange(f32 lo, f32 hi) noexcept;
    void PushParticle(const ParticleInit& init) noexcept;
    void RemoveAt(usize idx) noexcept;
    void SpawnAmbient(const WeatherConfig& cfg) noexcept;
    void SpawnRain(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept;
    void SpawnSnow(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept;
    void SpawnSand(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept;
    void SpawnGlow(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept;
    void SpawnLeaf(const WeatherConfig& cfg, ParticleLayer layer, Vec3 tint) noexcept;
    void StepSpawner(const WeatherConfig& cfg, f32 dt) noexcept;
    [[nodiscard]] bool StepOne(usize idx, f32 dt, f32 cam_dx_norm, f32 cam_dy_norm) noexcept;
    [[nodiscard]] f32 EffectiveAlpha(usize idx) const noexcept;
    [[nodiscard]] Vec3 SampleColor(usize idx) const noexcept;
    void EmitLayer(u8 layer, MutSpan<WeatherParticleVertex> out, usize& written, f32 view_w, f32 view_h) const noexcept;
    [[nodiscard]] usize CollectLightCandidates() noexcept;

    std::array<f32, kMaxWeatherParticles> m_pos_x{};
    std::array<f32, kMaxWeatherParticles> m_pos_y{};
    std::array<f32, kMaxWeatherParticles> m_vel_x{};
    std::array<f32, kMaxWeatherParticles> m_vel_y{};
    std::array<f32, kMaxWeatherParticles> m_size_x{};
    std::array<f32, kMaxWeatherParticles> m_size_y{};
    std::array<f32, kMaxWeatherParticles> m_life{};
    std::array<f32, kMaxWeatherParticles> m_max_life{};
    std::array<f32, kMaxWeatherParticles> m_phase{};
    std::array<f32, kMaxWeatherParticles> m_r{};
    std::array<f32, kMaxWeatherParticles> m_g{};
    std::array<f32, kMaxWeatherParticles> m_b{};
    std::array<f32, kMaxWeatherParticles> m_end_r{};
    std::array<f32, kMaxWeatherParticles> m_end_g{};
    std::array<f32, kMaxWeatherParticles> m_end_b{};
    std::array<f32, kMaxWeatherParticles> m_a{};
    std::array<f32, kMaxWeatherParticles> m_emissive{};
    std::array<f32, kMaxWeatherParticles> m_gravity{};
    std::array<f32, kMaxWeatherParticles> m_drag{};
    std::array<u8, kMaxWeatherParticles> m_kind{};
    std::array<u8, kMaxWeatherParticles> m_layer{};
    std::array<u8, kMaxWeatherParticles> m_flags{};

    std::array<usize, kMaxWeatherParticles> m_light_candidates{};
    std::array<f32, kMaxWeatherParticles> m_light_intensities{};

    usize m_count = 0u;
    u32 m_rng = kDefaultWeatherSeed;
    f32 m_spawn_accum = 0.0f;
    f32 m_logical_view_w = kDefaultWeatherViewW;
    u32 m_next_light_id = kInitialParticleLightId;
    bool m_vanilla_disabled = false;
};

static_assert(std::is_trivially_destructible_v<WeatherParticlePool>,
              "WeatherParticlePool must own zero heap allocations");

} // namespace client
