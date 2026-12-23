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
    u8 windup_frames = 8u;
    u8 cast_frames = 12u;
    u8 impact_frames = 10u;
    u8 recovery_frames = 8u;
    u8 hit_count = 1u;
    SpellCameraCue camera_cut = SpellCameraCue::PanTargets;
    f32 camera_shake = 0.0f;
    bool palette_flash = false;
    Vec4 flash_color{1.0f, 1.0f, 1.0f, 0.5f};
    u16 projectile_fx_id = 0u;
    u16 billboard_fx_id = 0u;
    u16 sound_cue_id = 0u;
    SpellBridgeKind bmagic_bridge = SpellBridgeKind::None;
    bool target_all_default = false;
    u8 default_status_bit = 0u;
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
};

struct SpellBridgeSpecs {
    Opt<BMagicRingSpec> ring{};
    Opt<BMagicBuffSpec> buff{};
    Opt<BMagicGroupHealSpec> group_heal{};
};

class SpellTimelineTable {
public:
    SpellTimelineTable();

    [[nodiscard]] const SpellTimelineDef* Find(u16 effect_id) const noexcept;
    [[nodiscard]] Span<const SpellTimelineDef> All() const noexcept { return m_entries; }
    [[nodiscard]] static SpellBridgeSpecs QueryBridge(const SpellTimelineDef& def) noexcept;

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

private:
    void AdvancePhase(SpellFrameCue& cue) noexcept;

    const SpellTimelineDef* m_def = nullptr;
    SpellPhase m_phase = SpellPhase::Idle;
    u32 m_frame = 0u;
    u16 m_hits_emitted = 0u;
    bool m_active = false;
};

} // namespace bof3
