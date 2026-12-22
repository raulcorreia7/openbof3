#include "campaign_control.hpp"

#include <bof3/types.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include <cmath>
#include <limits>

namespace bof3 {
namespace {

using core::Str;
using core::StrID;
using core::StrView;
using sim::LuauRuleContext;
using sim::RulePipelineRegistry;

constexpr StrView kDamagePipeline = CampaignRulePipelines::kDamage;
constexpr StrView kEncounterPipeline = CampaignRulePipelines::kEncounterDistance;

[[nodiscard]] i32 SaturateDamage(f64 value, i32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    constexpr i32 kLow = std::numeric_limits<i32>::min();
    constexpr i32 kHigh = std::numeric_limits<i32>::max();
    if (value <= static_cast<f64>(kLow)) return kLow;
    if (value >= static_cast<f64>(kHigh)) return kHigh;
    return static_cast<i32>(value);
}

[[nodiscard]] u32 SaturateDistance(f64 value, u32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    constexpr u32 kHigh = std::numeric_limits<u32>::max();
    if (value <= 0.0) return 0u;
    if (value >= static_cast<f64>(kHigh)) return kHigh;
    return static_cast<u32>(value);
}

i32 DamageTrampoline(CombatDamageModifier::Context context, i32 damage) noexcept {
    if (context.owner == nullptr) return damage;
    auto& rules = *static_cast<RulePipelineRegistry*>(context.owner);
    auto* const pipeline = rules.find<LuauRuleContext>(StrID{kDamagePipeline});
    if (!pipeline || pipeline->size() == 0u) return damage;
    try {
        LuauRuleContext rule_ctx{static_cast<f64>(damage), Str{"damage"}, {}};
        (void)pipeline->Execute(rule_ctx);
        return SaturateDamage(rule_ctx.value, damage);
    } catch (...) {
        return damage;
    }
}

u32 EncounterTrampoline(EncounterDistanceModifier::Context context, u32 distance, bool running) noexcept {
    if (context.owner == nullptr) return distance;
    auto& rules = *static_cast<RulePipelineRegistry*>(context.owner);
    auto* const pipeline = rules.find<LuauRuleContext>(StrID{kEncounterPipeline});
    if (!pipeline || pipeline->size() == 0u) return distance;
    try {
        LuauRuleContext rule_ctx{static_cast<f64>(distance), Str{"encounter"}, {}};
        rule_ctx.params.emplace(Str{"running"}, running ? 1.0 : 0.0);
        (void)pipeline->Execute(rule_ctx);
        return SaturateDistance(rule_ctx.value, distance);
    } catch (...) {
        return distance;
    }
}

} // namespace

void BindCombatModifier(openbof::modding::ModRuntime& runtime, CombatFormulas& combat) noexcept {
    combat.normal_damage_modifier.context.owner = &runtime.World().Rules();
    combat.normal_damage_modifier.callbacks.final_damage = &DamageTrampoline;
}

void BindEncounterModifier(openbof::modding::ModRuntime& runtime, EncounterPacing& encounters) noexcept {
    encounters.distance_modifier.context.owner = &runtime.World().Rules();
    encounters.distance_modifier.callbacks.field_distance = &EncounterTrampoline;
}

void UnbindCombatModifier(CombatFormulas& combat) noexcept {
    if (combat.normal_damage_modifier.callbacks.final_damage == &DamageTrampoline) {
        combat.normal_damage_modifier.callbacks.final_damage = nullptr;
        combat.normal_damage_modifier.context.owner = nullptr;
    }
}

void UnbindEncounterModifier(EncounterPacing& encounters) noexcept {
    if (encounters.distance_modifier.callbacks.field_distance == &EncounterTrampoline) {
        encounters.distance_modifier.callbacks.field_distance = nullptr;
        encounters.distance_modifier.context.owner = nullptr;
    }
}

CampaignControl::~CampaignControl() {
    Unbind();
}

void CampaignControl::Bind(openbof::modding::ModRuntime& runtime, CombatFormulas& combat,
                           EncounterPacing& encounters) noexcept {
    Unbind();
    BindCombatModifier(runtime, combat);
    BindEncounterModifier(runtime, encounters);
    m_combat = &combat;
    m_encounters = &encounters;
}

void CampaignControl::UnbindCombat() noexcept {
    if (m_combat == nullptr) return;
    UnbindCombatModifier(*m_combat);
    m_combat = nullptr;
}

void CampaignControl::UnbindEncounter() noexcept {
    if (m_encounters == nullptr) return;
    UnbindEncounterModifier(*m_encounters);
    m_encounters = nullptr;
}

void CampaignControl::Unbind() noexcept {
    UnbindCombat();
    UnbindEncounter();
}

} // namespace bof3
