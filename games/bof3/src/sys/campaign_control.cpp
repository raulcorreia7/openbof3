#include "campaign_control.hpp"

#include <bof3/types.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/mod_runtime.hpp>

#include <cmath>
#include <limits>

namespace bof3 {
namespace {

using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;
using engine::sim::LuauRuleContext;
using engine::sim::RulePipelineRegistry;

constexpr StrView kDamagePipeline = CampaignRulePipelines::damage;
constexpr StrView kEncounterPipeline = CampaignRulePipelines::encounter_distance;

[[nodiscard]] i32 saturate_damage(f64 value, i32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    constexpr i32 low = std::numeric_limits<i32>::min();
    constexpr i32 high = std::numeric_limits<i32>::max();
    if (value <= static_cast<f64>(low)) return low;
    if (value >= static_cast<f64>(high)) return high;
    return static_cast<i32>(value);
}

[[nodiscard]] u32 saturate_distance(f64 value, u32 fallback) noexcept {
    if (!std::isfinite(value)) return fallback;
    constexpr u32 high = std::numeric_limits<u32>::max();
    if (value <= 0.0) return 0u;
    if (value >= static_cast<f64>(high)) return high;
    return static_cast<u32>(value);
}

i32 damage_trampoline(CombatDamageModifier::Context context, i32 damage) noexcept {
    if (context.owner == nullptr) return damage;
    auto& rules = *static_cast<RulePipelineRegistry*>(context.owner);
    auto* const pipeline = rules.find<LuauRuleContext>(StrId{kDamagePipeline});
    if (!pipeline || pipeline->size() == 0u) return damage;
    try {
        LuauRuleContext rule_ctx{static_cast<f64>(damage), Str{"damage"}, {}};
        (void)pipeline->execute(rule_ctx);
        return saturate_damage(rule_ctx.value, damage);
    } catch (...) {
        return damage;
    }
}

u32 encounter_trampoline(EncounterDistanceModifier::Context context, u32 distance, bool running) noexcept {
    if (context.owner == nullptr) return distance;
    auto& rules = *static_cast<RulePipelineRegistry*>(context.owner);
    auto* const pipeline = rules.find<LuauRuleContext>(StrId{kEncounterPipeline});
    if (!pipeline || pipeline->size() == 0u) return distance;
    try {
        LuauRuleContext rule_ctx{static_cast<f64>(distance), Str{"encounter"}, {}};
        rule_ctx.params.emplace(Str{"running"}, running ? 1.0 : 0.0);
        (void)pipeline->execute(rule_ctx);
        return saturate_distance(rule_ctx.value, distance);
    } catch (...) {
        return distance;
    }
}

} // namespace

void bind_combat_modifier(openbof3::sdk::modding::ModRuntime& runtime, CombatFormulas& combat) noexcept {
    combat.normal_damage_modifier.context.owner = &runtime.world().rules();
    combat.normal_damage_modifier.callbacks.final_damage = &damage_trampoline;
}

void bind_encounter_modifier(openbof3::sdk::modding::ModRuntime& runtime, EncounterPacing& encounters) noexcept {
    encounters.distance_modifier.context.owner = &runtime.world().rules();
    encounters.distance_modifier.callbacks.field_distance = &encounter_trampoline;
}

void unbind_combat_modifier(CombatFormulas& combat) noexcept {
    if (combat.normal_damage_modifier.callbacks.final_damage == &damage_trampoline) {
        combat.normal_damage_modifier.callbacks.final_damage = nullptr;
        combat.normal_damage_modifier.context.owner = nullptr;
    }
}

void unbind_encounter_modifier(EncounterPacing& encounters) noexcept {
    if (encounters.distance_modifier.callbacks.field_distance == &encounter_trampoline) {
        encounters.distance_modifier.callbacks.field_distance = nullptr;
        encounters.distance_modifier.context.owner = nullptr;
    }
}

CampaignControl::~CampaignControl() {
    unbind();
}

void CampaignControl::bind(openbof3::sdk::modding::ModRuntime& runtime, CombatFormulas& combat,
                           EncounterPacing& encounters) noexcept {
    unbind();
    bind_combat_modifier(runtime, combat);
    bind_encounter_modifier(runtime, encounters);
    combat_ = &combat;
    encounters_ = &encounters;
}

void CampaignControl::unbind_combat() noexcept {
    if (combat_ == nullptr) return;
    unbind_combat_modifier(*combat_);
    combat_ = nullptr;
}

void CampaignControl::unbind_encounter() noexcept {
    if (encounters_ == nullptr) return;
    unbind_encounter_modifier(*encounters_);
    encounters_ = nullptr;
}

void CampaignControl::unbind() noexcept {
    unbind_combat();
    unbind_encounter();
}

} // namespace bof3
