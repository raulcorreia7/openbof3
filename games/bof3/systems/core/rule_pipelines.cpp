#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/sim/luau_host.hpp>

#include <cmath>
#include <cstring>

namespace bof3::modding {

void RegisterArenaRulePipelines(sim::RulePipelineRegistry& registry) {
    for (const StrView name : kAllRulePipelines) {
        (void)registry.GetOrCreate<ArenaRuleContext>(StrID{name});
    }
}

void RegisterLuauRulePipelines(sim::RulePipelineRegistry& registry) {
    for (const StrView name : kAllRulePipelines) {
        (void)registry.GetOrCreate<sim::LuauRuleContext>(StrID{name});
    }
}

RuleEvalResult EvaluateArenaRule(sim::RulePipelineRegistry& registry, FrameArena& arena, StrID pipeline, f64 base_value,
                                 StrID tag, Span<const ArenaRuleParam> params, entt::entity source,
                                 entt::entity target) {
    auto* pipe = registry.find<ArenaRuleContext>(pipeline);
    if (pipe == nullptr || pipe->size() == 0u || pipe->Dispatching()) {
        return {.value = base_value, .cancelled = false};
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

} // namespace bof3::modding
