#pragma once

// Data-driven spell timeline covering all 124 bmagic effect overlays, bridging to BMagicRules.

#include <bof3/bmagic_rules.hpp>
#include <bof3/types.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <array>
#include <span>

namespace bof3 {

inline constexpr usize kSpellTimelineCount = 124u;
inline constexpr u8 kDefaultSpellWindupFrames = 8u;
inline constexpr u8 kDefaultSpellCastFrames = 12u;
inline constexpr u8 kDefaultSpellImpactFrames = 10u;
inline constexpr u8 kDefaultSpellRecoveryFrames = 8u;
inline constexpr f32 kDefaultSpellFlashAlpha = 0.5f;

enum class SpellCategory : u8 {
    PhysicalSkill = 0,
    AttackSpell,
    Heal,
    Revive,
    Buff,
    Debuff,
    Status,
    Breath,
    Transform,
    Utility,
    DragonSpecial,
};

enum class SpellDispatchKind : u8 {
    Damage = 0,
    Heal,
    Revive,
    Buff,
    Debuff,
    Status,
    DrainHp,
    DrainAp,
    Escape,
    Identify,
    Steal,
    Transform,
    Utility,
};

enum class SpellCameraCue : u8 {
    None = 0,
    ZoomCaster,
    PanTargets,
    OrbitSweep,
    WideDramatic,
};

enum class SpellBridgeKind : u8 {
    None = 0,
    RingEbonfire,
    RingFlare,
    BuffCelerity,
    BuffSteroids,
    BuffLastResort,
    BuffRevive,
    GroupHealVitalize,
    GroupHealVigor,
    BoltChain,
    SpikeOrbit,
};

enum class SpellPhase : u8 {
    Idle = 0,
    Windup,
    Cast,
    Impact,
    Recovery,
    Done,
};

struct SpellTimelineDef {
    u16 effect_id = 0u;
    SpellCategory category = SpellCategory::AttackSpell;
    SpellDispatchKind dispatch = SpellDispatchKind::Damage;
    u16 element_mask = 0u;
    u8 windup_frames = kDefaultSpellWindupFrames;
    u8 cast_frames = kDefaultSpellCastFrames;
    u8 impact_frames = kDefaultSpellImpactFrames;
    u8 recovery_frames = kDefaultSpellRecoveryFrames;
    u8 hit_count = 1u;
    SpellCameraCue camera_cut = SpellCameraCue::PanTargets;
    f32 camera_shake = 0.0f;
    bool palette_flash = false;
    Vec4 flash_color{1.0f, 1.0f, 1.0f, kDefaultSpellFlashAlpha};
    u16 projectile_fx_id = 0u;
    u16 billboard_fx_id = 0u;
    u16 sound_cue_id = 0u;
    SpellBridgeKind bmagic_bridge = SpellBridgeKind::None;
    bool target_all_default = false;
    u8 default_status_bit = 0u;
};

struct SpellBridgeSpecs {
    Opt<BMagicRingSpec> ring{};
    Opt<BMagicBuffSpec> buff{};
    Opt<BMagicGroupHealSpec> group_heal{};
};

struct SpellVfxState {
    SpellBridgeKind bridge = SpellBridgeKind::None;
    SpellBridgeSpecs specs{};
    BMagicPaletteFadeDirection fade_direction = BMagicPaletteFadeDirection::Brighten;
    u8 fade_count = 0u;
    u8 fade_mode = 0u;
    i8 palette_delta = 0;
    u8 ring_radius_step = 0u;
    u8 ring_shade_level = 0u;
    u8 ring_mode = 0u;
    i32 spike_var0 = 0;
    i32 spike_var1 = 0;
    i32 spike_var2 = 0;
    i32 spike_var5 = 0;
    u8 spike_arg_count = 0u;
    u8 spike_timer = 0u;
    u8 spike_param_timer = 0u;
    u8 spike_step = 0u;
    u8 spike_glow_mask = 0u;
    bool spike_play_sound = false;
    bool orbiting = false;
    i16 orbit_angle = 0;
    i32 orbit_radius = 0;
    bool active = false;
    bool finished = false;
};

struct SpellVfxStepResult {
    i8 palette_delta = 0;
    u8 ring_radius_step = 0u;
    u8 ring_shade_level = 0u;
    u8 spike_glow_mask = 0u;
    bool spike_play_sound = false;
    i16 orbit_angle = 0;
    i32 orbit_radius = 0;
    bool finished = false;
};

struct SpellFrameCue {
    SpellPhase phase = SpellPhase::Idle;
    SpellCameraCue camera_cut = SpellCameraCue::None;
    f32 shake_magnitude = 0.0f;
    bool trigger_impact = false;
    bool trigger_sound = false;
    bool flash_active = false;
    Vec4 flash_color{1.0f, 1.0f, 1.0f, 0.0f};
    u16 sound_cue_id = 0u;
    u16 hit_index = 0u;
    bool completed = false;
    SpellVfxStepResult vfx{};
};

class SpellTimelineTable {
public:
    SpellTimelineTable();

    [[nodiscard]] const SpellTimelineDef* Find(u16 effect_id) const noexcept;
    [[nodiscard]] Span<const SpellTimelineDef> All() const noexcept { return m_entries; }
    [[nodiscard]] static SpellBridgeSpecs QueryBridge(const SpellTimelineDef& def) noexcept;

    // BMagicRules live-VFX helpers.
    [[nodiscard]] static BMagicRingSpec RingSpec(BMagicRingSpell spell) noexcept;
    [[nodiscard]] static BMagicBuffSpec BuffSpec(BMagicBuffSpell spell) noexcept;
    [[nodiscard]] static BMagicGroupHealSpec GroupHealSpec(BMagicGroupHealSpell spell) noexcept;
    [[nodiscard]] static BMagicPaletteFadeStep StepPaletteFade(BMagicPaletteFadeDirection direction, u8& count,
                                                               u8& mode) noexcept;
    [[nodiscard]] static bool StepRingExpand(u8& radius_step, u8& shade_level, u8& mode, u8 expand_limit) noexcept;
    [[nodiscard]] static BMagicBuffSpikeSpinStep StepBuffSpikeSpin(i32& var0, i32& var1, i32& var2, i32& var5,
                                                                   u8& arg_count, u8& timer, u8 param_timer,
                                                                   u8& step) noexcept;
    [[nodiscard]] static BMagicBuffSpikeOrbitStep StepBuffSpikeOrbit(i32 var0, i32& var1, u8& arg_count,
                                                                     u8& param_timer, u8& timer) noexcept;

    [[nodiscard]] static SpellVfxState InitBridgeVfx(const SpellTimelineDef& def) noexcept;
    [[nodiscard]] static SpellVfxStepResult StepBridgeVfx(SpellVfxState& state) noexcept;

private:
    std::array<SpellTimelineDef, kSpellTimelineCount> m_entries{};
};

class SpellPlayback {
public:
    void Start(const SpellTimelineDef& def) noexcept;
    void Reset() noexcept;
    [[nodiscard]] SpellFrameCue StepFrame() noexcept;

    [[nodiscard]] bool Active() const noexcept { return m_active && m_phase != SpellPhase::Done; }
    [[nodiscard]] SpellPhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] u32 FrameInPhase() const noexcept { return m_frame; }
    [[nodiscard]] const SpellTimelineDef* Current() const noexcept { return m_def; }
    [[nodiscard]] const SpellVfxState& VfxState() const noexcept { return m_vfx; }

private:
    void AdvancePhase(SpellFrameCue& cue) noexcept;

    const SpellTimelineDef* m_def = nullptr;
    SpellPhase m_phase = SpellPhase::Idle;
    u32 m_frame = 0u;
    u16 m_hits_emitted = 0u;
    bool m_active = false;
    SpellVfxState m_vfx{};
};

} // namespace bof3
