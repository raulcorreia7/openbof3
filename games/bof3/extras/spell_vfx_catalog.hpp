#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>

namespace bof3::extras {

using ::core::f32;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kBof3SpellActionCount = 212u;
inline constexpr usize kBof3DragonBreathCount = 18u;
inline constexpr u8 kBof3TiamatBreathId = 11u;
inline constexpr f32 kBof3MaxActorSpillCap = 0.35f;

inline constexpr u32 kOkabeHealRgb = 0x009E73u;
inline constexpr u32 kOkabeRegenEndRgb = 0xFFEFA8u;
inline constexpr u32 kOkabeDamageRgb = 0xD55E00u;
inline constexpr u32 kOkabeCritRgb = 0xF0E442u;
inline constexpr u32 kOkabeApLightRgb = 0x56B4E9u;
inline constexpr u32 kOkabeApDeepRgb = 0x0072B2u;
inline constexpr u32 kOkabePoisonRgb = 0xCC79A7u;
inline constexpr u32 kOkabePoisonEndRgb = 0x7A3E68u;
inline constexpr u32 kOkabeGoldRgb = 0xFFF4C8u;

// Matches client::CombatMotifId ordinals cleanly without coupling game code to engine::client.
enum class SpellMotifId : u8 {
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

enum class SpellHitstopTier : u8 {
    None = 0,
    Light = 1,
    Normal = 2,
    Heavy = 3,
};

enum class SpellHapticCue : u8 {
    UiTick = 0,
    LightHit = 1,
    HeavyHit = 2,
    CritImpact = 3,
    HealPulse = 4,
    RegenMote = 5,
    TransformShift = 6,
    TransformRevert = 7,
};

struct SpellPigmentPair {
    u32 start_rgb = kOkabeGoldRgb;
    u32 end_rgb = kOkabeDamageRgb;
};

struct SpellVfxEntry {
    SpellMotifId motif = SpellMotifId::SlashArc;
    SpellPigmentPair pigment{kOkabeGoldRgb, kOkabeDamageRgb};
    SpellHitstopTier hitstop = SpellHitstopTier::Light;
    SpellHapticCue haptic = SpellHapticCue::LightHit;
    u8 particle_budget = 6u;
    f32 actor_spill_cap = 0.25f;
    f32 emissive_scale = 0.80f;
    bool non_luminous = false;
};

[[nodiscard]] const SpellVfxEntry& LookupSpellActionVfx(u16 action_id) noexcept;
[[nodiscard]] const SpellVfxEntry& LookupDragonBreathVfx(u8 breath_id) noexcept;
[[nodiscard]] Span<const SpellVfxEntry> SpellActionVfxCatalog() noexcept;
[[nodiscard]] Span<const SpellVfxEntry> DragonBreathVfxCatalog() noexcept;

} // namespace bof3::extras
