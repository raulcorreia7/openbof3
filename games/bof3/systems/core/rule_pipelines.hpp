#pragma once

// Zero-allocation FrameArena-backed RulePipeline catalog for BOF3 (26 pipelines).
// Covers all 8 vanilla_caps pipelines plus combat, growth, master, dragon, encounter,
// and optional enhanced_modern hooks (enemy scaling, hazard mitigation, regen, pity).

#include <engine/core/memory/arena.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/entity_store.hpp>
#include <engine/sim/rule_pipeline.hpp>

#include <array>

namespace bof3::core {

using ::core::f64;
using ::core::FrameArena;
using ::core::i32;
using ::core::Opt;
using ::core::Span;
using ::core::StrID;
using ::core::StrView;
using ::core::usize;

inline constexpr usize kRulePipelineCount = 26u;

// All 26 canonical BOF3 RulePipeline IDs (8 vanilla_caps + 18 gameplay/modern hooks).
inline constexpr std::array<StrView, kRulePipelineCount> kAllRulePipelines{{
    // 8 vanilla_caps compatibility pipelines (packs/vanilla_caps/scripts/control.luau)
    "bof3.stat_clamp_hp",
    "bof3.stat_clamp_pwr",
    "bof3.stat_clamp_level",
    "bof3.party_limit",
    "bof3.gear_slot_limit",
    "bof3.stack_limit",
    "bof3.zenny_limit",
    "bof3.village_food_limit",
    // 8 core combat pipelines
    "battle.damage",
    "battle.hit",
    "battle.crit",
    "battle.turn_speed",
    "battle.ex_turn",
    "battle.escape",
    "battle.exp",
    "battle.zenny",
    // 4 evicted modern-scaling/QoL pipelines (identity in packs/base, active in packs/enhanced_modern)
    "battle.enemy_stat",
    "battle.hazard_damage",
    "battle.turn_regen",
    "battle.drop_pity",
    // 6 growth, master, dragon, and encounter pipelines
    "character.stat",
    "master.level_threshold",
    "master.stat_delta",
    "dragon.ap_drain",
    "dragon.stat_mult",
    "field.encounter_rate",
}};

struct ArenaRuleParam {
    StrID key{};
    f64 value = 0.0;
};

// Zero-heap-allocation rule execution context whose parameter slice lives in FrameArena.
struct ArenaRuleContext {
    f64 value = 0.0;
    StrID tag{};
    sim::Entity source = sim::kNullEntity;
    sim::Entity target = sim::kNullEntity;
    Span<const ArenaRuleParam> params{};

    [[nodiscard]] Opt<f64> FindParam(StrID key) const noexcept {
        for (const ArenaRuleParam& p : params) {
            if (p.key == key) return p.value;
        }
        return {};
    }
};

struct RuleEvalResult {
    f64 value = 0.0;
    bool cancelled = false;
};

// Registers all 26 zero-alloc ArenaRuleContext pipelines on `registry`.
void RegisterArenaRulePipelines(sim::RulePipelineRegistry& registry);

// Registers all 26 LuauRuleContext pipelines on `registry` for Luau control.luau scripts.
void RegisterLuauRulePipelines(sim::RulePipelineRegistry& registry);

// Evaluates an ArenaRuleContext pipeline using `arena` for parameter storage (zero heap allocations).
[[nodiscard]] RuleEvalResult EvaluateArenaRule(sim::RulePipelineRegistry& registry, FrameArena& arena, StrID pipeline,
                                               f64 base_value, StrID tag = {}, Span<const ArenaRuleParam> params = {},
                                               sim::Entity source = sim::kNullEntity,
                                               sim::Entity target = sim::kNullEntity);

// Evaluates a LuauRuleContext pipeline if registered and non-empty; returns base_value otherwise.
[[nodiscard]] RuleEvalResult EvaluateLuauRule(const sim::RulePipelineRegistry* registry, StrID pipeline, f64 base_value,
                                              StrView tag = {}, Span<const std::pair<StrView, f64>> params = {});

} // namespace bof3::core
