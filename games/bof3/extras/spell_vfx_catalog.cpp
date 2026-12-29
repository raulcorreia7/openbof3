#include <bof3/extras/spell_vfx_catalog.hpp>

namespace bof3::extras {

namespace {

using CombatMotifId = SpellMotifId;
using HapticCueKind = SpellHapticCue;
using HitstopTier = SpellHitstopTier;
using PigmentPair = SpellPigmentPair;

enum class ActionArchetype : u8 {
    Slash = 0,
    Claw = 1,
    HeavySlam = 2,
    Parry = 3,
    Crit = 4,
    Fire = 5,
    Inferno = 6,
    Ice = 7,
    Thunder = 8,
    Wind = 9,
    Earth = 10,
    Water = 11,
    Holy = 12,
    DarkVoid = 13,
    Breath = 14,
    Heal = 15,
    Revive = 16,
    Buff = 17,
    Ward = 18,
    Focus = 19,
    Poison = 20,
    Status = 21,
    Sonic = 22,
    Drain = 23,
    Transform = 24,
    TiamatShadow = 25,
};

constexpr std::array<SpellVfxEntry, 26u> kArchetypes = {{
    {CombatMotifId::SlashArc,
     {0xFFF0C8u, 0xE88C3Au},
     HitstopTier::Light,
     HapticCueKind::LightHit,
     6u,
     0.20f,
     0.65f,
     false},
    {CombatMotifId::ClawRend,
     {0xFFE4B8u, kOkabeDamageRgb},
     HitstopTier::Light,
     HapticCueKind::LightHit,
     7u,
     0.22f,
     0.65f,
     false},
    {CombatMotifId::HeavySlam,
     {0xE8C888u, 0x7A5430u},
     HitstopTier::Normal,
     HapticCueKind::HeavyHit,
     8u,
     0.24f,
     0.50f,
     false},
    {CombatMotifId::ParryFlash,
     {kOkabeApLightRgb, kOkabeApDeepRgb},
     HitstopTier::Light,
     HapticCueKind::UiTick,
     6u,
     0.22f,
     0.78f,
     false},
    {CombatMotifId::CriticalBurst,
     {kOkabeCritRgb, kOkabeDamageRgb},
     HitstopTier::Heavy,
     HapticCueKind::CritImpact,
     12u,
     0.32f,
     0.92f,
     false},
    {CombatMotifId::FireBurst,
     {0xFFE07Au, kOkabeDamageRgb},
     HitstopTier::Normal,
     HapticCueKind::LightHit,
     8u,
     0.28f,
     0.88f,
     false},
    {CombatMotifId::InfernoPillar,
     {kOkabeCritRgb, kOkabeDamageRgb},
     HitstopTier::Heavy,
     HapticCueKind::HeavyHit,
     12u,
     0.35f,
     0.95f,
     false},
    {CombatMotifId::IceNova,
     {kOkabeApLightRgb, kOkabeApDeepRgb},
     HitstopTier::Normal,
     HapticCueKind::LightHit,
     9u,
     0.28f,
     0.84f,
     false},
    {CombatMotifId::ThunderStrike,
     {kOkabeCritRgb, kOkabeApLightRgb},
     HitstopTier::Heavy,
     HapticCueKind::CritImpact,
     10u,
     0.35f,
     0.96f,
     false},
    {CombatMotifId::WindCyclone,
     {0xCEFFB8u, 0x58C088u},
     HitstopTier::Normal,
     HapticCueKind::LightHit,
     8u,
     0.24f,
     0.78f,
     false},
    {CombatMotifId::EarthQuake,
     {0xECC47Cu, 0x9C6834u},
     HitstopTier::Heavy,
     HapticCueKind::HeavyHit,
     10u,
     0.28f,
     0.70f,
     false},
    {CombatMotifId::TidalSurge,
     {kOkabeApLightRgb, kOkabeApDeepRgb},
     HitstopTier::Normal,
     HapticCueKind::LightHit,
     9u,
     0.26f,
     0.76f,
     false},
    {CombatMotifId::HolyRadiance,
     {kOkabeGoldRgb, kOkabeHealRgb},
     HitstopTier::Heavy,
     HapticCueKind::CritImpact,
     12u,
     0.35f,
     0.94f,
     false},
    {CombatMotifId::DarkVoid,
     {kOkabePoisonRgb, kOkabePoisonEndRgb},
     HitstopTier::Normal,
     HapticCueKind::HeavyHit,
     9u,
     0.22f,
     0.72f,
     false},
    {CombatMotifId::BreathStream,
     {0xFFE48Cu, kOkabeDamageRgb},
     HitstopTier::Heavy,
     HapticCueKind::HeavyHit,
     12u,
     0.35f,
     0.90f,
     false},
    {CombatMotifId::HealBloom,
     {kOkabeHealRgb, kOkabeRegenEndRgb},
     HitstopTier::None,
     HapticCueKind::HealPulse,
     8u,
     0.22f,
     0.72f,
     false},
    {CombatMotifId::RevivePillar,
     {kOkabeGoldRgb, kOkabeApLightRgb},
     HitstopTier::Normal,
     HapticCueKind::HealPulse,
     10u,
     0.32f,
     0.90f,
     false},
    {CombatMotifId::StatBuffAura,
     {kOkabeGoldRgb, kOkabeDamageRgb},
     HitstopTier::None,
     HapticCueKind::HealPulse,
     6u,
     0.22f,
     0.65f,
     false},
    {CombatMotifId::WardBarrier,
     {kOkabeApLightRgb, kOkabeApDeepRgb},
     HitstopTier::None,
     HapticCueKind::HealPulse,
     6u,
     0.24f,
     0.78f,
     false},
    {CombatMotifId::StanceFocus,
     {kOkabeApLightRgb, kOkabeGoldRgb},
     HitstopTier::None,
     HapticCueKind::UiTick,
     6u,
     0.22f,
     0.70f,
     false},
    {CombatMotifId::VenomCloud,
     {kOkabePoisonRgb, kOkabePoisonEndRgb},
     HitstopTier::Light,
     HapticCueKind::LightHit,
     8u,
     0.0f,
     0.0f,
     true},
    {CombatMotifId::StatusSpiral,
     {kOkabePoisonRgb, 0x624898u},
     HitstopTier::Light,
     HapticCueKind::LightHit,
     7u,
     0.18f,
     0.55f,
     false},
    {CombatMotifId::SonicPulse,
     {kOkabeApLightRgb, 0x7098F0u},
     HitstopTier::Normal,
     HapticCueKind::HeavyHit,
     8u,
     0.24f,
     0.70f,
     false},
    {CombatMotifId::DrainSiphon,
     {kOkabePoisonRgb, kOkabeHealRgb},
     HitstopTier::Light,
     HapticCueKind::LightHit,
     8u,
     0.22f,
     0.68f,
     false},
    {CombatMotifId::TransformShift,
     {kOkabeApLightRgb, kOkabeGoldRgb},
     HitstopTier::Heavy,
     HapticCueKind::TransformShift,
     12u,
     0.35f,
     0.90f,
     false},
    {CombatMotifId::DarkVoid,
     {kOkabePoisonRgb, kOkabePoisonEndRgb},
     HitstopTier::Heavy,
     HapticCueKind::HeavyHit,
     10u,
     0.0f,
     0.0f,
     true},
}};

struct ActionRange {
    usize end;
    ActionArchetype archetype;
};

constexpr usize kMeleeRangeStart = 132u;
constexpr usize kMeleeRangeEnd = 156u;
constexpr usize kMeleeVariantCount = 4u;
constexpr std::array<ActionArchetype, kMeleeVariantCount> kMeleeVariants = {
    ActionArchetype::Slash,
    ActionArchetype::Claw,
    ActionArchetype::HeavySlam,
    ActionArchetype::Crit,
};

constexpr usize kActionRangeCount = 22u;
constexpr std::array<ActionRange, kActionRangeCount> kActionRanges = {{
    {10u, ActionArchetype::Heal},       {16u, ActionArchetype::Revive},
    {24u, ActionArchetype::Fire},       {32u, ActionArchetype::Inferno},
    {40u, ActionArchetype::Ice},        {48u, ActionArchetype::Water},
    {56u, ActionArchetype::Thunder},    {64u, ActionArchetype::Wind},
    {72u, ActionArchetype::Earth},      {80u, ActionArchetype::Holy},
    {88u, ActionArchetype::Buff},       {96u, ActionArchetype::Ward},
    {106u, ActionArchetype::Poison},    {116u, ActionArchetype::Status},
    {124u, ActionArchetype::Drain},     {132u, ActionArchetype::DarkVoid},
    {166u, ActionArchetype::Focus},     {176u, ActionArchetype::Parry},
    {186u, ActionArchetype::Sonic},     {196u, ActionArchetype::Breath},
    {204u, ActionArchetype::Transform}, {kBof3SpellActionCount, ActionArchetype::Inferno},
}};

constexpr ActionArchetype ClassifyBof3Action(usize id) noexcept {
    if (id >= kMeleeRangeStart && id < kMeleeRangeEnd) {
        return kMeleeVariants[id % kMeleeVariantCount];
    }
    for (const ActionRange& range : kActionRanges) {
        if (id < range.end) return range.archetype;
    }
    return ActionArchetype::Inferno;
}

constexpr std::array<SpellVfxEntry, kBof3SpellActionCount> BuildSpellActionTable() noexcept {
    std::array<SpellVfxEntry, kBof3SpellActionCount> table{};
    for (usize i = 0u; i < kBof3SpellActionCount; ++i) {
        table[i] = kArchetypes[static_cast<usize>(ClassifyBof3Action(i))];
    }
    return table;
}

constexpr std::array<SpellVfxEntry, kBof3SpellActionCount> kSpellActionTable = BuildSpellActionTable();

constexpr std::array<SpellVfxEntry, kBof3DragonBreathCount> kDragonBreathTable = {{
    kArchetypes[static_cast<usize>(ActionArchetype::Breath)],       // 0: Whelp Flame Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Holy)],         // 1: Elder Radiant Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Slash)],        // 2: Warrior Aura Slash
    kArchetypes[static_cast<usize>(ActionArchetype::Earth)],        // 3: Behemoth Seismic Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Holy)],         // 4: True Kaiser Solar Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Breath)],       // 5: Trygon Tri-Element Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Inferno)],      // 6: Wildfire Inferno Breath
    kArchetypes[static_cast<usize>(ActionArchetype::DarkVoid)],     // 7: Failure Kaiser Unstable Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Crit)],         // 8: Berserk Kaiser Crimson Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Fire)],         // 9: Failure Whelp Ember Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Wind)],         // 10: Hybrid Gale Breath
    kArchetypes[static_cast<usize>(ActionArchetype::TiamatShadow)], // 11: Tiamat (non-luminous shadow breath)
    kArchetypes[static_cast<usize>(ActionArchetype::Thunder)],      // 12: Myrmidon Thunder Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Ice)],          // 13: Mammoth Glacial Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Sonic)],        // 14: Pygmy Sonic Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Inferno)],      // 15: Fusion Fire/Force Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Water)],        // 16: Fusion Tidal/Ice Breath
    kArchetypes[static_cast<usize>(ActionArchetype::Thunder)],      // 17: Fusion Thunder/Radiant Breath
}};

constexpr bool ValidateCatalogInvariants() noexcept {
    for (const SpellVfxEntry& e : kSpellActionTable) {
        if (e.actor_spill_cap > kBof3MaxActorSpillCap || e.particle_budget == 0u) return false;
        if (e.non_luminous && e.emissive_scale != 0.0f) return false;
    }
    for (const SpellVfxEntry& e : kDragonBreathTable) {
        if (e.actor_spill_cap > kBof3MaxActorSpillCap || e.particle_budget == 0u) return false;
        if (e.non_luminous && e.emissive_scale != 0.0f) return false;
    }
    const SpellVfxEntry& tiamat = kDragonBreathTable[kBof3TiamatBreathId];
    return tiamat.non_luminous && tiamat.emissive_scale == 0.0f;
}

static_assert(ValidateCatalogInvariants(), "BOF3 spell VFX catalog violates spill-cap or non-luminous invariants");

} // namespace

const SpellVfxEntry& LookupSpellActionVfx(u16 action_id) noexcept {
    return (action_id < kBof3SpellActionCount) ? kSpellActionTable[action_id] : kSpellActionTable[0];
}

const SpellVfxEntry& LookupDragonBreathVfx(u8 breath_id) noexcept {
    return (breath_id < kBof3DragonBreathCount) ? kDragonBreathTable[breath_id] : kDragonBreathTable[0];
}

Span<const SpellVfxEntry> SpellActionVfxCatalog() noexcept {
    return kSpellActionTable;
}

Span<const SpellVfxEntry> DragonBreathVfxCatalog() noexcept {
    return kDragonBreathTable;
}

} // namespace bof3::extras
