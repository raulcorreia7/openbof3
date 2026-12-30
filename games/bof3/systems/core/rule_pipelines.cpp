#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace bof3::core {
namespace {

using ::core::literals::operator""_id;

thread_local ActiveRuleContext g_active_rules{};

// Reverse lookup table for compile-time StrID tags and parameter keys used across BOF3 rule sites.
[[nodiscard]] StrView ResolveKnownArenaStrId(StrID id) noexcept {
    if (id.empty()) return {};
    struct NamedId {
        StrID id;
        StrView name;
    };
    constexpr std::array<NamedId, 32u> kKnownIds{{
        {"hp"_id, "hp"},
        {"ap"_id, "ap"},
        {"pwr"_id, "pwr"},
        {"power"_id, "power"},
        {"def"_id, "def"},
        {"defense"_id, "defense"},
        {"agl"_id, "agl"},
        {"agility"_id, "agility"},
        {"int"_id, "int"},
        {"intelligence"_id, "intelligence"},
        {"level"_id, "level"},
        {"master_id"_id, "master_id"},
        {"physical"_id, "physical"},
        {"normal"_id, "normal"},
        {"magic"_id, "magic"},
        {"breath"_id, "breath"},
        {"spell"_id, "spell"},
        {"party"_id, "party"},
        {"enemy"_id, "enemy"},
        {"boss"_id, "boss"},
        {"buy"_id, "buy"},
        {"sell"_id, "sell"},
        {"world_tier"_id, "world_tier"},
        {"favored_party"_id, "favored_party"},
        {"misses"_id, "misses"},
        {"ceiling"_id, "ceiling"},
        {"max_pool"_id, "max_pool"},
        {"regen_pct"_id, "regen_pct"},
        {"attempt"_id, "attempt"},
        {"agi_diff"_id, "agi_diff"},
        {"item_id"_id, "item_id"},
        {"category"_id, "category"},
    }};
    for (const NamedId& entry : kKnownIds) {
        if (entry.id == id) return entry.name;
    }
    return ::core::GlobalInterner().Resolve(id).View();
}

} // namespace

ActiveRuleContext CurrentActiveRules() noexcept {
    return g_active_rules;
}

ScopedActiveRules::ScopedActiveRules(const sim::RulePipelineRegistry* rules, bool vanilla_caps) noexcept
    : m_previous(g_active_rules) {
    g_active_rules = ActiveRuleContext{.rules = rules, .vanilla_caps = vanilla_caps};
}

ScopedActiveRules::~ScopedActiveRules() noexcept {
    g_active_rules = m_previous;
}

void RegisterArenaRulePipelines(sim::RulePipelineRegistry& registry) {
    for (const StrView name : kAllRulePipelines) {
        (void)registry.GetOrCreate<ArenaRuleContext>(StrID{name});
    }
    for (const StrView name : kShopRulePipelines) {
        (void)registry.GetOrCreate<ArenaRuleContext>(StrID{name});
    }
}

void RegisterLuauRulePipelines(sim::RulePipelineRegistry& registry) {
    constexpr auto kScriptCaps = std::to_array<StrView>({
        "bof3.stat_clamp_ap",
        "bof3.stat_clamp_agl",
        "bof3.stat_clamp_def",
        "bof3.stat_clamp_int",
        "bof3.damage_limit",
        "bof3.battle_enemy_limit",
        "bof3.village_fairy_limit",
    });
    for (const StrView name : kScriptCaps) {
        (void)registry.GetOrCreate<sim::LuauRuleContext>(StrID{name});
    }
    for (const StrView name : kAllRulePipelines) {
        (void)registry.GetOrCreate<sim::LuauRuleContext>(StrID{name});
    }
    for (const StrView name : kShopRulePipelines) {
        (void)registry.GetOrCreate<sim::LuauRuleContext>(StrID{name});
    }
}

RuleEvalResult EvaluateArenaRule(sim::RulePipelineRegistry& registry, FrameArena& arena, StrID pipeline, f64 base_value,
                                 StrID tag, Span<const ArenaRuleParam> params, u64 source, u64 target) {
    auto* pipe = registry.find<ArenaRuleContext>(pipeline);
    if (pipe == nullptr || pipe->size() == 0u || pipe->Dispatching()) {
        const StrView tag_view = ResolveKnownArenaStrId(tag);
        ::core::SmallVector<std::pair<StrView, f64>, 16u> luau_params{};
        for (const ArenaRuleParam& p : params) {
            const StrView key_view = ResolveKnownArenaStrId(p.key);
            if (!key_view.empty() && std::isfinite(p.value)) {
                luau_params.emplace_back(key_view, p.value);
            }
        }
        if (source != 0u) {
            luau_params.emplace_back("source", static_cast<f64>(source));
        }
        if (target != 0u) {
            luau_params.emplace_back("target", static_cast<f64>(target));
        }
        return EvaluateLuauRule(&registry, pipeline, base_value, tag_view, luau_params);
    }

    auto& cur = arena.Current();
    const ::core::ArenaMark mark = cur.Mark();
    Span<const ArenaRuleParam> arena_params{};
    if (!params.empty()) {
        auto* raw = cur.Alloc<ArenaRuleParam>(params.size());
        if (raw != nullptr) {
            std::memcpy(raw, params.data(), params.size() * sizeof(ArenaRuleParam));
            arena_params = Span<const ArenaRuleParam>{raw, params.size()};
        }
    }

    ArenaRuleContext ctx{
        .value = base_value,
        .tag = tag,
        .source = source,
        .target = target,
        .params = arena_params,
    };
    const bool completed = pipe->Execute(ctx);
    cur.Rewind(mark);
    return {
        .value = std::isfinite(ctx.value) ? ctx.value : base_value,
        .cancelled = !completed,
    };
}

RuleEvalResult EvaluateLuauRule(const sim::RulePipelineRegistry* registry, StrID pipeline, f64 base_value, StrView tag,
                                Span<const std::pair<StrView, f64>> params) {
    if (registry == nullptr || pipeline.empty()) {
        return {.value = base_value, .cancelled = false};
    }
    auto* mutable_registry = const_cast<sim::RulePipelineRegistry*>(registry);
    auto* pipe = mutable_registry->find<sim::LuauRuleContext>(pipeline);
    if (pipe == nullptr || pipe->size() == 0u || pipe->Dispatching()) {
        return {.value = base_value, .cancelled = false};
    }

    sim::LuauRuleContext ctx{};
    ctx.value = base_value;
    if (!tag.empty()) ctx.tag.assign(tag);
    if (!params.empty()) {
        ctx.params.reserve(params.size());
        for (const auto& [key, val] : params) {
            if (!key.empty() && std::isfinite(val)) {
                ctx.params.insert_or_assign(::core::Str{key}, val);
            }
        }
    }
    const bool completed = pipe->Execute(ctx);
    return {
        .value = std::isfinite(ctx.value) ? ctx.value : base_value,
        .cancelled = !completed,
    };
}

} // namespace bof3::core
