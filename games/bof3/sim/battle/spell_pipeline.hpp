#pragma once

// 100% data-driven and Luau-scriptable Spell Pipeline runner.
// Executes abilities from Plane 1 bof3::data::PrototypeCatalog + bof3::sim_rules
// + sim::LuauHost (rules.* / events.*) with zero hardcoded per-boss hacks.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/rules/rule_engine.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>

#include <span>
#include <vector>

namespace bof3::sim_battle {

enum class SpellEffectKind : u8 {
    MagicDamage = 0u,
    PhysicalSkill = 1u,
    BreathDamage = 2u,
    Heal = 3u,
    Revive = 4u,
    StatusInflict = 5u,
    StatusCure = 6u,
    StatModifier = 7u,
    ApDrain = 8u,
    FocusBoost = 9u,
    MeditationBoost = 10u,
    DragonRevert = 11u,
    NoOp = 12u,
    Barrier = 13u,
};

struct SpellSpec {
    u32 ability_id = 0u;
    Str name{};
    SpellEffectKind kind = SpellEffectKind::MagicDamage;
    i64 ap_cost = 0;
    i64 power = 0;
    i64 breath_divisor = 2;
    u16 element_mask = 0u;
    u8 targeting_flags = 0u;
    u8 ability_type = 0u;
    u8 ability_flags = 0u;
    u16 status_mask = 0u;
    u8 stat_index = 0u;
    i16 stat_delta = 0;
    bool use_special_element_table = false;
    bool learnable = false;
    bool silenceable = false;
    bool physical_pose = false;
};

struct SpellVfxTrigger {
    u32 ability_id = 0u;
    u32 caster_slot = 0u;
    u32 seed_salt = 0u;
    u16 element_mask = 0u;
    u16 target_count = 0u;
    std::array<u32, 6u> phase_ticks{8u, 6u, 12u, 10u, 18u, 12u};
};

struct SpellExecutionResult {
    bool succeeded = false;
    bool cancelled_by_rule = false;
    u32 resolved_ability_id = 0u;
    i64 ap_spent = 0;
    std::vector<TargetHitRecord> hits{};
    bool dragon_reverted = false;
    SpellVfxTrigger vfx_trigger{};
};

// Authentic 32-slot Recall and Magic Shuffle / Trump random spell tables.
inline constexpr std::array<u32, 32u> kRecallAbilityTable{{
    118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u,
    91u,  91u,  94u,  94u,  100u, 97u,  103u, 92u,  95u,  101u, 98u,  70u,  75u,  82u,  84u,  85u,
}};

inline constexpr std::array<u32, 32u> kMagicShuffleAbilityTable{{
    118u, 118u, 118u, 118u, 118u, 118u, 118u, 118u, 91u, 91u, 94u, 94u, 100u, 97u,  103u, 92u,
    95u,  101u, 98u,  102u, 106u, 93u,  96u,  70u,  71u, 75u, 82u, 84u, 85u,  107u, 108u, 55u,
}};

namespace internal {

inline constexpr u8 kAbilityTypeMask = 0x03u;
inline constexpr usize kInlineSideSize = 8u;
using PartyDefenses = ::core::SmallVector<i64, kInlineSideSize>;

[[nodiscard]] PartyDefenses CollectPartyDefenses(const BattleState& state);
[[nodiscard]] sim_rules::PhysicalDamageRequest BuildPhysicalAttack(const Combatant& attacker, const Combatant& target,
                                                                   PartyFormation formation, Span<const i64> defenses);
void RescaleCombatantStats(Combatant& combatant, const sim_rules::RuleLimits& limits) noexcept;

} // namespace internal

// Registers data-driven spell and boss AI Luau rule pipelines on `registry`.
void RegisterBattleScriptRulePipelines(sim::RulePipelineRegistry& registry);

// Builds a SpellSpec directly from a Plane 1 AbilityPrototype record.
[[nodiscard]] SpellSpec BuildSpellSpecFromPrototype(const data::AbilityPrototype& proto);

class SpellPipelineRunner {
public:
    SpellPipelineRunner(const data::PrototypeCatalog* catalog = nullptr, const sim_rules::RuleEngine* rules = nullptr,
                        sim::EventBus* event_bus = nullptr, sim::LuauHost* luau = nullptr) noexcept;

    void SetCatalog(const data::PrototypeCatalog* catalog) noexcept { m_catalog = catalog; }
    void SetRuleEngine(const sim_rules::RuleEngine* rules) noexcept { m_rules = rules; }
    void SetEventBus(sim::EventBus* event_bus) noexcept { m_event_bus = event_bus; }
    void SetLuauHost(sim::LuauHost* luau) noexcept { m_luau = luau; }

    void RegisterOverrideSpec(SpellSpec spec);
    [[nodiscard]] Opt<SpellSpec> ResolveSpec(u32 ability_id) const;

    // Resolves Recall (36), Magic Shuffle (37), and Trump (140) using the retail 32-slot tables.
    [[nodiscard]] static u32 ResolveRandomAbility(u32 ability_id, sim_rules::DeterministicRng& rng) noexcept;

    // Computes effective AP cost after applying the Luau "spell.ap_cost" pipeline.
    [[nodiscard]] i64 ComputeEffectiveApCost(const SpellSpec& spec, const Combatant& caster) const;

    // Expands a TargetSpec into concrete living (or KO for revive) combatant slot IDs.
    [[nodiscard]] static std::vector<u32> ResolveTargets(const BattleState& state, const Combatant& caster,
                                                         const SpellSpec& spec, const TargetSpec& requested);

    // Executes the complete declarative spell pipeline against `state`.
    [[nodiscard]] SpellExecutionResult Execute(BattleState& state, u32 caster_slot, u32 ability_id,
                                               const TargetSpec& target, bool charge_ap = true) const;

private:
    const data::PrototypeCatalog* m_catalog = nullptr;
    const sim_rules::RuleEngine* m_rules = nullptr;
    sim::EventBus* m_event_bus = nullptr;
    sim::LuauHost* m_luau = nullptr;
    std::vector<SpellSpec> m_overrides{};
};

} // namespace bof3::sim_battle
