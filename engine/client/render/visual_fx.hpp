#pragma once

#include <engine/client/render/weather_particles.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <type_traits>

namespace client {

using core::f32;
using core::i16;
using core::i32;
using core::MutSpan;
using core::Span;
using core::StrView;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;
using core::Vec3;

inline constexpr usize kImpactPulseSlotCount = 4u;
inline constexpr usize kMaxLocalLightSlots = 3u;
inline constexpr usize kMaxShadowCasterSlots = 6u;
inline constexpr usize kMaxActiveCombatAuras = 6u;
inline constexpr usize kMaxPerSideCombatAuras = 3u;
inline constexpr usize kCombatMotifCount = 25u;
inline constexpr usize kTransformPaletteCount = 26u;
inline constexpr usize kStatBuffPaletteCount = 4u;

inline constexpr f32 kImpactPulseAttackSec = 0.028f;
inline constexpr f32 kImpactPulseDecayPower = 2.0f;
inline constexpr f32 kDefaultVisualViewportW = 320.0f;
inline constexpr f32 kDefaultVisualViewportH = 240.0f;
inline constexpr f32 kDefaultViewportCenterX = 160.0f;
inline constexpr f32 kDefaultViewportCenterY = 120.0f;
inline constexpr f32 kDefaultImpactRadius = 48.0f;
inline constexpr f32 kDefaultImpactDurationSec = 0.28f;
inline constexpr f32 kDefaultBeamAlpha = 0.36f;
inline constexpr f32 kDefaultBeamSize = 0.95f;
inline constexpr f32 kDefaultGlimmerSize = 0.80f;
inline constexpr f32 kDefaultCascadeEmissive = 0.58f;
inline constexpr f32 kDefaultCustomImpulseRadius = 40.0f;
inline constexpr f32 kDefaultCustomImpulseDurationSec = 0.20f;
inline constexpr u32 kDefaultImpulseWarmRgb = 0xFFE4A8u;
inline constexpr f32 kDefaultElementGravity = -0.20f;
inline constexpr f32 kDefaultElementDrag = 2.2f;
inline constexpr f32 kDefaultElementSpeed = 0.28f;
inline constexpr f32 kDefaultElementEmissive = 0.85f;
inline constexpr f32 kDefaultAuraBeamStrength = 0.45f;
inline constexpr u32 kDefaultAuraStartRgb = 0xFFE694u;
inline constexpr u32 kDefaultAuraEndRgb = 0xF08C34u;

inline constexpr u16 kElementBitFire = 1u << 0u;
inline constexpr u16 kElementBitIce = 1u << 1u;
inline constexpr u16 kElementBitThunder = 1u << 2u;
inline constexpr u16 kElementBitEarth = 1u << 3u;
inline constexpr u16 kElementBitWind = 1u << 4u;
inline constexpr u16 kElementBitHoly = 1u << 5u;
inline constexpr u16 kElementBitArcane = (1u << 6u) | (1u << 7u) | (1u << 8u);

inline constexpr u16 kAuraFlagActive = 1u << 0u;
inline constexpr u16 kAuraFlagTransform = 1u << 1u;
inline constexpr u16 kAuraFlagWard = 1u << 2u;
inline constexpr u16 kAuraFlagStance = 1u << 3u;
inline constexpr u16 kAuraFlagStatBuff = 1u << 4u;
inline constexpr u16 kAuraFlagPoisoned = 1u << 5u;
inline constexpr u16 kAuraFlagCurse = 1u << 6u;

enum class ElementKind : u8 {
    Neutral = 0,
    Fire = 1,
    Ice = 2,
    Thunder = 3,
    Wind = 4,
    Holy = 5,
    Earth = 6,
    Arcane = 7,
};

enum class LightImpulsePreset : u8 {
    Custom = 0,
    Fire = 1,
    Ice = 2,
    Thunder = 3,
    Wind = 4,
    Holy = 5,
    Earth = 6,
    Arcane = 7,
    Transform = 8,
    Heal = 9,
};

enum class AuraTier : u8 {
    None = 0,
    Ailment = 1,
    StatBuff = 2,
    Stance = 3,
    Ward = 4,
    Transform = 5,
};

enum class VisualMotifKind : u8 {
    Burst = 0,
    PillarAndGlimmer = 1,
    SustainedMote = 2,
    ActiveSpellStream = 3,
    MicroPresence = 4,
    CombatProcedural = 5,
};

enum class CombatMotifId : u8 {
    SlashArc = 0,
    ClawRend = 1,
    HeavySlam = 2,
    ParryFlash = 3,
    CriticalBurst = 4,
    FireBurst = 5,
    InfernoPillar = 6,
    IceNova = 7,
    ThunderStrike = 8,
    WindCyclone = 9,
    EarthQuake = 10,
    TidalSurge = 11,
    HolyRadiance = 12,
    DarkVoid = 13,
    BreathStream = 14,
    HealBloom = 15,
    RevivePillar = 16,
    StatBuffAura = 17,
    WardBarrier = 18,
    StanceFocus = 19,
    VenomCloud = 20,
    StatusSpiral = 21,
    SonicPulse = 22,
    DrainSiphon = 23,
    TransformShift = 24,
};

enum class VisualLuminanceTier : u8 {
    NonLuminous = 0,
    SubtleGlint = 1,
    ElementalGlow = 2,
    RadiantUltimate = 3,
};

struct PigmentPair {
    u32 start_rgb = kDefaultWhiteRgb;
    u32 end_rgb = kDefaultWhiteRgb;
};

struct VisualFxPolicy {
    bool vanilla_disabled = false;
    bool flash_reduction = false;
    bool diorama_details = false;
    bool reduced_motion = false;
    i32 combat_particles = 0;
    i32 spell_particles = 0;
    i32 status_aura_fx = 0;
    i32 battle_modern_fx = 0;
};

struct VisualViewportCoord {
    f32 norm_x = 0.5f;
    f32 norm_y = 0.5f;
    f32 screen_x = kDefaultViewportCenterX;
    f32 screen_y = kDefaultViewportCenterY;
    bool in_view = true;
};

struct ElementalVisualSignature {
    ElementKind element = ElementKind::Neutral;
    f32 shader_element_hint = 0.0f;
    ParticleKind primary_kind = ParticleKind::HolyMote;
    ParticleKind accent_kind = ParticleKind::StarGlimmer;
    LightImpulsePreset impulse_preset = LightImpulsePreset::Holy;
    PigmentPair pigment{};
    f32 gravity = kDefaultElementGravity;
    f32 drag = kDefaultElementDrag;
    f32 speed = kDefaultElementSpeed;
    f32 emissive = kDefaultElementEmissive;
};

struct ActorAuraInput {
    u16 aura_flags = 0u;
    u8 form_or_stat_hint = 0u;
    bool stance_focused = false;
};

struct ActorAuraSignature {
    AuraTier tier = AuraTier::None;
    i32 priority = 0;
    f32 shader_kind = 1.0f;
    f32 beam_strength = kDefaultAuraBeamStrength;
    PigmentPair pigment{kDefaultAuraStartRgb, kDefaultAuraEndRgb};
    bool active = false;
};

struct CombatAuraCandidate {
    u32 actor_index = 0u;
    u8 team = 0u;
    bool is_active = false;
    bool is_target = false;
    bool alive = true;
    bool visible = true;
    bool map_view = false;
    ActorAuraSignature sig{};
};

enum class FeedbackCategory : u8 {
    Combat = 0,
    Field = 1,
    Ui = 2,
};

struct FeedbackGatePolicy {
    bool vanilla = false;
    bool focused = true;
    bool resimulating = false;
    bool combat_vib = true;
    bool field_vib = true;
    bool ui_vib = true;
    f32 vibration_strength = 1.0f;
    f32 screen_shake = 1.0f;
    bool audio_ducking = false;
    bool flash_reduction = false;
    bool reduced_motion = false;
};

struct FilteredRumble {
    f32 low_frequency = 0.0f;
    f32 high_frequency = 0.0f;
    u32 duration_ms = 0u;
    bool active = false;
};

struct ImpactPulseDesc {
    f32 screen_x = kDefaultViewportCenterX;
    f32 screen_y = kDefaultViewportCenterY;
    f32 intensity = 0.0f;
    f32 radius = kDefaultImpactRadius;
    f32 duration_sec = kDefaultImpactDurationSec;
    f32 attack_sec = kImpactPulseAttackSec;
    f32 decay_power = kImpactPulseDecayPower;
    u32 color_rgb = kDefaultWhiteRgb;
    bool shockwave = false;
};

struct ImpactPulse {
    f32 screen_x = kDefaultViewportCenterX;
    f32 screen_y = kDefaultViewportCenterY;
    f32 peak_intensity = 0.0f;
    f32 current_intensity = 0.0f;
    f32 radius = kDefaultImpactRadius;
    f32 elapsed_sec = 0.0f;
    f32 duration_sec = kDefaultImpactDurationSec;
    f32 attack_sec = kImpactPulseAttackSec;
    f32 decay_power = kImpactPulseDecayPower;
    u32 color_rgb = kDefaultWhiteRgb;
    bool shockwave = false;
    bool active = false;
};

struct LocalLightSlot {
    Vec3 position{0.0f, 0.0f, 0.0f};
    f32 radius = 0.0f;
    Vec3 linear_color{0.0f, 0.0f, 0.0f};
    f32 intensity = 0.0f;
    f32 remaining_sec = 0.0f;
    f32 duration_sec = 0.0f;
    u32 source_id = 0u;
    bool active = false;
};

struct ShadowCasterDesc {
    Vec3 anchor_pos{0.0f, 0.0f, 0.0f};
    Vec3 foot_pos{0.0f, 0.0f, 0.0f};
    f32 radius = 0.0f;
    f32 height = 0.0f;
    f32 opacity = 1.0f;
    u32 entity_id = 0u;
    bool grounded = true;
    bool active = false;
};

struct VisualDispatchGates {
    bool allow_particles = true;
    bool allow_impulses = true;
    bool allow_waves = true;
};

struct VisualMotifDesc {
    VisualMotifKind kind = VisualMotifKind::Burst;
    bool emit_primary = false;
    ParticleEmitParams primary{};
    bool emit_secondary = false;
    ParticleEmitParams secondary{};
    VisualViewportCoord anchor{};
    PigmentPair cascade_pigment{};
    usize beam_count = 0u;
    usize glimmer_count = 0u;
    f32 beam_alpha = kDefaultBeamAlpha;
    f32 beam_size = kDefaultBeamSize;
    f32 glimmer_size = kDefaultGlimmerSize;
    f32 cascade_emissive = kDefaultCascadeEmissive;
    bool cascade_world_anchored = false;
    bool cascade_animated_lifetime = false;
    VisualLuminanceTier luminance = VisualLuminanceTier::NonLuminous;
    bool use_preset_impulse = false;
    LightImpulsePreset impulse_preset = LightImpulsePreset::Custom;
    f32 preset_impulse_scale = 0.0f;
    u32 custom_impulse_rgb = kDefaultImpulseWarmRgb;
    f32 custom_impulse_radius = kDefaultCustomImpulseRadius;
    f32 custom_impulse_peak = 0.0f;
    f32 custom_impulse_duration_sec = kDefaultCustomImpulseDurationSec;
    bool trigger_wave = false;
    ImpactPulseDesc wave{};
};

struct VisualDispatchResult {
    usize emitted_particles = 0u;
    u32 impulse_id = 0u;
    bool wave_triggered = false;
};

[[nodiscard]] PigmentPair ResolveTransformPigment(u8 form_index) noexcept;
[[nodiscard]] PigmentPair ResolveStatBuffPigment(u8 stat_index) noexcept;
[[nodiscard]] ElementalVisualSignature ResolveElementalSignature(ElementKind element) noexcept;
[[nodiscard]] ElementalVisualSignature ResolveElementalSignature(u16 element_mask) noexcept;
[[nodiscard]] ActorAuraSignature ResolveActorAuraSignature(const ActorAuraInput& actor) noexcept;
[[nodiscard]] usize SelectTopCombatAuras(Span<const CombatAuraCandidate> candidates,
                                         MutSpan<CombatAuraCandidate> out_slots) noexcept;
[[nodiscard]] FilteredRumble FilterRumbleOutput(const FeedbackGatePolicy& policy, FeedbackCategory category,
                                                f32 low_freq, f32 high_freq, u32 duration_ms) noexcept;

struct OptionalCoordSpec {
    i16 raw_x = 0;
    i16 raw_y = 0;
    i16 unset_sentinel = -1;
    f32 viewport_w = kDefaultVisualViewportW;
    f32 viewport_h = kDefaultVisualViewportH;
    f32 fallback_x = kDefaultViewportCenterX;
    f32 fallback_y = kDefaultViewportCenterY;
};

struct PillarMotifSpec {
    PigmentPair pigment{};
    usize beam_count = 2u;
    usize glimmer_count = 3u;
    f32 beam_alpha = kDefaultBeamAlpha;
    f32 emissive = kDefaultCascadeEmissive;
    bool world_anchored = false;
};

struct SustainedMoteSpec {
    ParticleKind kind = ParticleKind::AuraMote;
    PigmentPair pigment{};
    f32 gravity = kDefaultElementGravity;
    f32 speed = 0.08f;
    f32 life_sec = 0.75f;
    f32 alpha_scale = 0.65f;
    f32 emissive = 0.45f;
};

struct MicroPresenceSpec {
    ParticleKind kind = ParticleKind::HolyMote;
    usize count = 2u;
    f32 spread_x = 0.04f;
    f32 spread_y = 0.04f;
    f32 speed = 0.10f;
    f32 size = 0.75f;
    f32 life_sec = 0.55f;
    f32 emissive = 0.50f;
    u32 color_rgb = kDefaultWhiteRgb;
};

struct CombatMotifParams {
    VisualViewportCoord anchor{};
    VisualViewportCoord origin{};
    i32 level = 2;
    f32 intensity = 1.0f;
    u8 pigment_hint = 0u;
    bool has_trajectory = false;
};

[[nodiscard]] f32 VisualIntensityScale(i32 level) noexcept;
[[nodiscard]] VisualViewportCoord MapScreenToVisualCoord(f32 screen_x, f32 screen_y,
                                                         f32 viewport_w = kDefaultVisualViewportW,
                                                         f32 viewport_h = kDefaultVisualViewportH) noexcept;
[[nodiscard]] VisualViewportCoord MapOptionalScreenToVisualCoord(const OptionalCoordSpec& spec) noexcept;
[[nodiscard]] f32 ComputeVisualTrajectoryAngle(const VisualViewportCoord& from, const VisualViewportCoord& to,
                                               f32 fallback_rad) noexcept;
[[nodiscard]] f32 EvaluateImpactPulseEnvelope(f32 elapsed_sec, f32 duration_sec, f32 attack_sec = kImpactPulseAttackSec,
                                              f32 decay_power = kImpactPulseDecayPower) noexcept;

[[nodiscard]] VisualMotifDesc MakeBurstMotif(const VisualViewportCoord& anchor,
                                             const ParticleEmitParams& primary) noexcept;
[[nodiscard]] VisualMotifDesc MakePillarAndGlimmerMotif(const VisualViewportCoord& anchor,
                                                        const PillarMotifSpec& spec) noexcept;
[[nodiscard]] VisualMotifDesc MakeSustainedMoteMotif(const VisualViewportCoord& anchor,
                                                     const SustainedMoteSpec& spec) noexcept;
[[nodiscard]] VisualMotifDesc MakeActiveSpellStreamMotif(const VisualViewportCoord& anchor, u16 element_mask, i32 level,
                                                         bool spell_active) noexcept;
[[nodiscard]] VisualMotifDesc MakeMicroPresenceMotif(const VisualViewportCoord& anchor,
                                                     const MicroPresenceSpec& spec) noexcept;
[[nodiscard]] StrView CombatMotifName(CombatMotifId id) noexcept;
[[nodiscard]] VisualMotifDesc MakeCombatMotif(CombatMotifId id, const CombatMotifParams& params) noexcept;

class VisualFxSystem final {
public:
    void SetPolicy(const VisualFxPolicy& policy) noexcept;
    [[nodiscard]] const VisualFxPolicy& Policy() const noexcept { return m_policy; }

    void SetViewportSize(f32 width, f32 height) noexcept;
    [[nodiscard]] VisualViewportCoord MapScreen(f32 screen_x, f32 screen_y) const noexcept;

    VisualDispatchResult Dispatch(const VisualMotifDesc& motif, WeatherParticlePool& pool,
                                  VisualDispatchGates gates = {}) noexcept;

    bool TriggerImpactPulse(const ImpactPulseDesc& pulse) noexcept;
    void ClearImpactPulses() noexcept;
    void Step(f32 dt_sec) noexcept;

    [[nodiscard]] bool QueryPeakImpactPulse(ImpactPulse& out) const noexcept;
    [[nodiscard]] usize ActiveImpactPulseCount() const noexcept { return m_active_pulse_count; }
    [[nodiscard]] Span<const ImpactPulse> ImpactPulses() const noexcept { return m_impact_pulses; }

    void ClearLocalLights() noexcept;
    bool SubmitLocalLight(const LocalLightSlot& light) noexcept;
    [[nodiscard]] usize ActiveLocalLightCount() const noexcept { return m_local_light_count; }
    [[nodiscard]] Span<const LocalLightSlot> LocalLights() const noexcept { return m_local_lights; }

    void ClearShadowCasters() noexcept;
    bool SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept;
    [[nodiscard]] usize ActiveShadowCasterCount() const noexcept { return m_shadow_caster_count; }
    [[nodiscard]] Span<const ShadowCasterDesc> ShadowCasters() const noexcept { return m_shadow_casters; }

    [[nodiscard]] bool TryConsumeEventSequence(u64 event_seq) noexcept;
    void ClearOnSceneCut() noexcept;
    void Reset() noexcept;

private:
    [[nodiscard]] u32 DispatchMotifImpulse(const VisualMotifDesc& motif) noexcept;
    void StepLocalLights(f32 dt_sec) noexcept;

    VisualFxPolicy m_policy{};
    f32 m_viewport_w = kDefaultVisualViewportW;
    f32 m_viewport_h = kDefaultVisualViewportH;
    std::array<ImpactPulse, kImpactPulseSlotCount> m_impact_pulses{};
    usize m_active_pulse_count = 0u;
    std::array<LocalLightSlot, kMaxLocalLightSlots> m_local_lights{};
    usize m_local_light_count = 0u;
    std::array<ShadowCasterDesc, kMaxShadowCasterSlots> m_shadow_casters{};
    usize m_shadow_caster_count = 0u;
    u32 m_next_impulse_id = 1u;
    u64 m_last_event_seq = 0u;
};

static_assert(std::is_trivially_destructible_v<VisualFxSystem>, "VisualFxSystem must own zero heap allocations");

} // namespace client
