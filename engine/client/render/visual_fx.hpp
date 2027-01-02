#pragma once

#include <engine/client/render/weather_particles.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <type_traits>
#include <vector>

namespace client {

namespace internal {
struct WorldCameraBasis;
}

using core::f32;
using core::f64;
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
using core::Vec2;
using core::Vec3;

inline constexpr usize kImpactPulseSlotCount = 4u;
inline constexpr usize kMaxLocalLightSlots = 64u;
inline constexpr usize kInitialShadowCasterReserve = 32u;
inline constexpr usize kDefaultCombatAuraSlots = 6u;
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
inline constexpr f32 kDefaultBeamAlpha = 0.38f;
inline constexpr f32 kDefaultBeamSize = 0.86f;
inline constexpr f32 kDefaultGlimmerSize = 0.80f;
inline constexpr f32 kDefaultCascadeEmissive = 0.52f;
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

// Okabe-Ito CVD-safe canonical palette constants.
inline constexpr u32 kOkabeHealRgb = 0x009E73u;
inline constexpr u32 kOkabeRegenEndRgb = 0xFFEFA8u;
inline constexpr u32 kOkabeDamageRgb = 0xD55E00u;
inline constexpr u32 kOkabeCritRgb = 0xF0E442u;
inline constexpr u32 kOkabeApLightRgb = 0x56B4E9u;
inline constexpr u32 kOkabeApDeepRgb = 0x0072B2u;
inline constexpr u32 kOkabePoisonRgb = 0xCC79A7u;
inline constexpr u32 kOkabePoisonEndRgb = 0x7A3E68u;
inline constexpr u32 kOkabeGoldRgb = 0xFFF4C8u;

// Strict particle & luminance readability caps.
inline constexpr usize kMaxRegenParticles = 5u;
inline constexpr usize kMaxHealApParticles = 10u;
inline constexpr usize kMaxCritWeakParticles = 14u;
inline constexpr usize kMaxIdleAuraMotes = 2u;
inline constexpr f32 kMaxRegenImpulseIntensity = 0.05f;
inline constexpr f32 kMaxBattleWavePeakIntensity = 0.50f;
inline constexpr f32 kMaxActorSpillCap = 0.35f;

// XAG 118 / WCAG 2.1 SC 2.3.1 flash safety limits.
inline constexpr usize kMaxFlashesPerSecond = 3u;
inline constexpr f64 kFlashWindowSec = 1.0;
inline constexpr f32 kMaxFlashAreaRatio = 0.20f;
inline constexpr f32 kMaxSafeFlashAreaRatio = 0.195f;

// Tiered ms-authored hitstop & trauma camera shake constants.
inline constexpr f32 kHitstopLightMs = 42.0f;
inline constexpr f32 kHitstopNormalMs = 83.0f;
inline constexpr f32 kHitstopHeavyMs = 167.0f;
inline constexpr f32 kMaxHitstopMs = 350.0f;
inline constexpr f32 kHitstopLightComboCapMs = 84.0f;
inline constexpr f32 kDefaultTraumaDecayPerSec = 1.8f;
inline constexpr f32 kDefaultMaxShakeOffsetPx = 6.0f;
inline constexpr f32 kGroundedVerticalShakeBias = 0.35f;

// ERM-safe calibrated haptic mixer constants.
inline constexpr f32 kHapticQuantumMs = 16.7f;
inline constexpr f32 kErmMinLowDurationMs = 20.0f;
inline constexpr f32 kErmSafeLowDurationMs = 34.0f;
inline constexpr f32 kHapticTriggerFoldGain = 0.35f;
inline constexpr f32 kHapticAmbientDuckBufferMs = 100.0f;
inline constexpr f32 kHapticMinHfCooldownMs = 40.0f;
inline constexpr f32 kHapticMinLfCooldownMs = 100.0f;
inline constexpr f32 kHapticTransformShiftCooldownMs = 500.0f;
inline constexpr f32 kHapticTransformRevertCooldownMs = 300.0f;
inline constexpr usize kHapticCueCount = 8u;
inline constexpr usize kMaxHapticCueSteps = 6u;
inline constexpr usize kMaxActiveHapticVoices = 8u;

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
    f32 view_z = 0.0f;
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
    bool sampled_cue = false;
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
    bool sampled_cue = false;
};

enum class LightPriorityTier : u8 {
    PersistentWorld = 0u,
    SecondaryAccent = 1u,
};

struct LocalLightSlot {
    Vec3 position{0.0f, 0.0f, 0.0f};
    f32 radius = 0.0f;
    Vec3 linear_color{0.0f, 0.0f, 0.0f};
    f32 intensity = 0.0f;
    f32 remaining_sec = 0.0f;
    f32 duration_sec = 0.0f;
    u32 source_id = 0u;
    LightPriorityTier priority = LightPriorityTier::PersistentWorld;
    LightSpace space = LightSpace::Screen; // Pixel coordinates with positive view depth, or a world-space sphere.
    bool casts_shadow = false;
    bool frame_owned = false;
    bool active = false;
    bool sampled_cue = false;
};

struct ShadowCasterDesc {
    Vec3 anchor_pos{0.0f, 0.0f, 0.0f};
    Vec3 foot_pos{0.0f, 0.0f, 0.0f};
    f32 radius = 0.0f;
    f32 height = 0.0f;
    f32 opacity = 1.0f;
    u64 entity_id = 0u;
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
[[nodiscard]] std::vector<CombatAuraCandidate> SelectRankedCombatAuras(Span<const CombatAuraCandidate> candidates);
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

// Subtle, calm, sovereign 'Alive World' secondary-accent feedback cues for battle actions/states
// and field interactions (<= 48px reach, <= 0.35 intensity, zero floating hoops, zero world-shadow
// reduction).
enum class AliveWorldCue : u8 {
    BattleAttack = 0u,
    BattleCrit = 1u,
    BattleDefend = 2u,
    BattleCounter = 3u,
    BattleBuff = 4u,
    BattleDebuff = 5u,
    BattleExTurn = 6u,
    BattleLowHp = 7u,
    BattleLevelUp = 8u,
    FieldChestOpen = 9u,
    FieldSaveDiary = 10u,
    FieldPersonalAction = 11u,
    FieldCampfire = 12u,
    FieldDoorOpen = 13u,
};

[[nodiscard]] VisualMotifDesc MakeAliveWorldCueAt(AliveWorldCue cue, const VisualViewportCoord& anchor) noexcept;
[[nodiscard]] VisualMotifDesc MakeAliveWorldCue(AliveWorldCue cue, Vec2 screen_pos, f32 view_z = 0.0f) noexcept;

enum class VitalsFeedbackKind : u8 {
    HpRegen = 0,
    Heal = 1,
    ApRestore = 2,
    PoisonDrain = 3,
    Damage = 4,
    Critical = 5,
};

struct VitalsFeedbackResult {
    usize emitted_particles = 0u;
    f32 light_impulse_intensity = 0.0f;
    u32 start_rgb = 0u;
    u32 end_rgb = 0u;
};

[[nodiscard]] VitalsFeedbackResult EmitMinimalVitalsFeedback(WeatherParticlePool& pool, VitalsFeedbackKind kind,
                                                             Vec2 screen_pos, f32 intensity = 1.0f,
                                                             f32 viewport_w = kDefaultVisualViewportW,
                                                             f32 viewport_h = kDefaultVisualViewportH) noexcept;

struct FlashRequest {
    f64 wall_clock_sec = 0.0;
    f32 intensity = 0.0f;
    f32 screen_area_ratio = 0.0f;
    bool flash_reduction = false;
};

struct FlashDecision {
    bool allowed = false;
    f32 clamped_intensity = 0.0f;
    f32 clamped_area_ratio = 0.0f;
    usize flashes_in_window = 0u;
};

class FlashSafetyGovernor final {
public:
    [[nodiscard]] FlashDecision TryApprove(const FlashRequest& req) noexcept;
    [[nodiscard]] usize FlashesInWindow(f64 wall_clock_sec) const noexcept;
    void Reset() noexcept;

private:
    void PruneExpired(f64 wall_clock_sec) noexcept;

    std::array<f64, kMaxFlashesPerSecond> m_timestamps{};
    usize m_count = 0u;
};

enum class TransformBeat : u8 {
    Gather = 0,
    Expand = 1,
    Settle = 2,
};

struct TransformShiftSpec {
    VisualViewportCoord anchor{};
    PigmentPair pigment{kOkabeApLightRgb, kOkabeGoldRgb};
    TransformBeat beat = TransformBeat::Gather;
    f32 intensity = 1.0f;
    f32 actor_spill_cap = kMaxActorSpillCap;
    bool non_luminous = false;
};

struct TransformShiftResult {
    usize emitted_particles = 0u;
    u32 impulse_id = 0u;
    bool wave_triggered = false;
    f32 applied_emissive = 0.0f;
    f32 applied_wave_peak = 0.0f;
};

enum class HitstopTier : u8 {
    None = 0,
    Light = 1,
    Normal = 2,
    Heavy = 3,
};

[[nodiscard]] constexpr f32 HitstopDurationMs(HitstopTier tier) noexcept {
    switch (tier) {
    case HitstopTier::None:
        return 0.0f;
    case HitstopTier::Light:
        return kHitstopLightMs;
    case HitstopTier::Normal:
        return kHitstopNormalMs;
    case HitstopTier::Heavy:
        return kHitstopHeavyMs;
    }
    return 0.0f;
}

struct TraumaShakeRequest {
    f32 amount = 0.0f;
    f32 distance = 0.0f;
    f32 distance_falloff = 0.02f;
    bool grounded_hit = true;
};

struct TraumaShakeOutput {
    Vec2 offset_px{0.0f, 0.0f};
    f32 trauma = 0.0f;
    f32 shake_intensity = 0.0f;
};

class KinestheticsState final {
public:
    void TriggerHitstop(HitstopTier tier, bool hitstop_enabled = true) noexcept;
    void AddHitstopMs(f32 duration_ms, bool hitstop_enabled = true) noexcept;
    void AddTrauma(const TraumaShakeRequest& req) noexcept;
    void Step(f32 dt_sec) noexcept;

    [[nodiscard]] bool ActorFrozen() const noexcept { return m_hitstop_remaining_ms > 0.0f; }
    [[nodiscard]] f32 HitstopRemainingMs() const noexcept { return m_hitstop_remaining_ms; }
    [[nodiscard]] f32 Trauma() const noexcept { return m_trauma; }
    [[nodiscard]] TraumaShakeOutput EvaluateShake(f32 screen_shake_scale = 1.0f, bool reduced_motion = false,
                                                  f32 max_offset_px = kDefaultMaxShakeOffsetPx) const noexcept;
    void Reset() noexcept;

private:
    f32 m_hitstop_remaining_ms = 0.0f;
    f32 m_light_combo_accum_ms = 0.0f;
    f32 m_trauma = 0.0f;
    f32 m_noise_time_sec = 0.0f;
    bool m_grounded_bias = true;
};

enum class HapticPriority : u8 {
    P0_Critical = 0,
    P1_Impact = 1,
    P2_Ui = 2,
    P3_Ambient = 3,
};

enum class HapticCueKind : u8 {
    UiTick = 0,
    LightHit = 1,
    HeavyHit = 2,
    CritImpact = 3,
    HealPulse = 4,
    RegenMote = 5,
    TransformShift = 6,
    TransformRevert = 7,
};

struct HapticStep {
    f32 low = 0.0f;
    f32 high = 0.0f;
    f32 trigger_l = 0.0f;
    f32 trigger_r = 0.0f;
    f32 duration_ms = kHapticQuantumMs;
};

struct HapticCueDef {
    HapticCueKind kind = HapticCueKind::UiTick;
    HapticPriority priority = HapticPriority::P2_Ui;
    f32 cooldown_ms = kHapticMinHfCooldownMs;
    usize step_count = 1u;
    std::array<HapticStep, kMaxHapticCueSteps> steps{};
};

struct HapticMotorFrame {
    u16 low_u16 = 0u;
    u16 high_u16 = 0u;
    u16 trigger_l_u16 = 0u;
    u16 trigger_r_u16 = 0u;
    bool is_stop_frame = false;
    bool active = false;
};

struct HapticMixerConfig {
    bool enabled = true;
    f32 master_strength = 1.0f;
    bool has_trigger_motors = false;
    bool fatigue_governor_enabled = true;
};

[[nodiscard]] constexpr u16 NormalizeHapticToU16(f32 value) noexcept {
    const f32 clamped = value <= 0.0f ? 0.0f : (value >= 1.0f ? 1.0f : value);
    return static_cast<u16>(clamped * 65535.0f + 0.5f);
}

[[nodiscard]] const HapticCueDef& ResolveHapticCueDef(HapticCueKind kind) noexcept;

class HapticFeedbackMixer final {
public:
    void SetConfig(const HapticMixerConfig& cfg) noexcept { m_config = cfg; }
    [[nodiscard]] const HapticMixerConfig& Config() const noexcept { return m_config; }

    bool Trigger(HapticCueKind kind, f32 intensity = 1.0f) noexcept;
    [[nodiscard]] HapticMotorFrame Step(f32 dt_ms) noexcept;
    [[nodiscard]] f32 FatigueGain() const noexcept { return m_fatigue_gain; }
    [[nodiscard]] bool IsAmbientDucked() const noexcept { return m_ambient_duck_remaining_ms > 0.0f; }
    void Reset() noexcept;

private:
    struct ActiveVoice {
        HapticCueKind kind = HapticCueKind::UiTick;
        HapticPriority priority = HapticPriority::P2_Ui;
        f32 intensity = 1.0f;
        usize step_index = 0u;
        f32 step_elapsed_ms = 0.0f;
        bool active = false;
    };

    struct MixedChannels {
        f32 low = 0.0f;
        f32 high = 0.0f;
        f32 trig_l = 0.0f;
        f32 trig_r = 0.0f;
        bool any = false;
    };

    [[nodiscard]] MixedChannels MixActiveVoices() noexcept;
    void AdvanceVoices(f32 dt_ms) noexcept;

    HapticMixerConfig m_config{};
    std::array<ActiveVoice, kMaxActiveHapticVoices> m_voices{};
    std::array<f32, kHapticCueCount> m_cooldowns_ms{};
    f32 m_ambient_duck_remaining_ms = 0.0f;
    f32 m_fatigue_load = 0.0f;
    f32 m_fatigue_gain = 1.0f;
    bool m_was_active = false;
};

class VisualFxSystem final {
public:
    void SetPolicy(const VisualFxPolicy& policy) noexcept;
    [[nodiscard]] const VisualFxPolicy& Policy() const noexcept { return m_policy; }
    void SetViewportSize(f32 width, f32 height) noexcept;
    [[nodiscard]] Vec2 FxViewportSize() const noexcept { return Vec2{m_viewport_w, m_viewport_h}; }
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
    void AnchorTimedLights(const internal::WorldCameraBasis& camera) noexcept;
    void ClearFrameLocalLights() noexcept;
    bool SubmitLocalLight(const LocalLightSlot& light) noexcept;
    [[nodiscard]] bool HasTimedLocalLights() const noexcept;
    [[nodiscard]] usize ActiveLocalLightCount() const noexcept { return m_local_light_count; }
    [[nodiscard]] Span<const LocalLightSlot> LocalLights() const noexcept { return m_local_lights; }
    void ClearShadowCasters() noexcept;
    bool SubmitShadowCaster(const ShadowCasterDesc& caster) noexcept;
    [[nodiscard]] usize ActiveShadowCasterCount() const noexcept { return m_shadow_caster_count; }
    [[nodiscard]] Span<const ShadowCasterDesc> ShadowCasters() const noexcept { return m_shadow_casters; }

    [[nodiscard]] bool TryConsumeEventSequence(u64 event_seq) noexcept;
    void ClearSampledCues() noexcept;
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
    std::vector<ShadowCasterDesc> m_shadow_casters{};
    usize m_shadow_caster_count = 0u;
    u32 m_next_impulse_id = 1u;
    u64 m_last_event_seq = 0u;
};

static_assert(std::is_trivially_destructible_v<FlashSafetyGovernor>,
              "FlashSafetyGovernor must own zero heap allocations");
static_assert(std::is_trivially_destructible_v<KinestheticsState>, "KinestheticsState must own zero heap allocations");
static_assert(std::is_trivially_destructible_v<HapticFeedbackMixer>,
              "HapticFeedbackMixer must own zero heap allocations");

inline constexpr f64 kMaxAudioHapticSkewMs = 20.0;

[[nodiscard]] constexpr bool IsAudioHapticAligned(f64 haptic_ms, f64 audio_ms) noexcept {
    const f64 delta = haptic_ms >= audio_ms ? (haptic_ms - audio_ms) : (audio_ms - haptic_ms);
    return delta <= kMaxAudioHapticSkewMs;
}

[[nodiscard]] TransformShiftResult EmitTransformShiftChoreography(const TransformShiftSpec& spec,
                                                                  WeatherParticlePool& pool,
                                                                  VisualFxSystem* fx = nullptr) noexcept;

} // namespace client
