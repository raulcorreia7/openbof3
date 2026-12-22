#include <bof3/systems/stats.hpp>
#include <engine/sim/reactive.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace bof3::systems {

namespace {

constexpr i64 kMinResolvedMaxHp = 1;
constexpr i64 kMinResolvedStatValue = 0;
constexpr f64 kMinResolvedRatePct = 0.0;
constexpr f64 kPercentToUnitScale = 0.01;
constexpr f64 kUnitFactor = 1.0;
constexpr usize kInlineCollectedModCapacity = 16u;
constexpr usize kInlineDestroyListCapacity = 8u;
constexpr usize kInlineDirtyBatchCapacity = 16u;

struct StatReactorTag {};

[[nodiscard]] i64 round_i64(f64 value) noexcept {
    return static_cast<i64>(std::llround(value));
}

void on_modifier_signal(entt::registry& reg, entt::entity mod_entity) {
    if (const auto* mod = reg.try_get<StatModifier>(mod_entity)) {
        if (mod->owner != entt::null && reg.valid(mod->owner)) {
            mark_stats_dirty(reg, mod->owner);
        }
    }
}

[[nodiscard]] f64 read_stat_fields(const auto& attrs, StatKind kind) noexcept {
    switch (kind) {
    case StatKind::MaxHp:
        return static_cast<f64>(attrs.max_hp);
    case StatKind::MaxAp:
        return static_cast<f64>(attrs.max_ap);
    case StatKind::Power:
        return static_cast<f64>(attrs.power);
    case StatKind::Defense:
        return static_cast<f64>(attrs.defense);
    case StatKind::Agility:
        return static_cast<f64>(attrs.agility);
    case StatKind::Intelligence:
        return static_cast<f64>(attrs.intelligence);
    case StatKind::Luck:
        return static_cast<f64>(attrs.luck);
    case StatKind::CritRate:
        return attrs.crit_rate;
    case StatKind::Evasion:
        return attrs.evasion;
    case StatKind::Accuracy:
        return attrs.accuracy;
    case StatKind::Count:
        break;
    }
    return 0.0;
}

void write_stat_fields(auto& attrs, StatKind kind, f64 value) noexcept {
    switch (kind) {
    case StatKind::MaxHp:
        attrs.max_hp = std::max<i64>(kMinResolvedMaxHp, round_i64(value));
        break;
    case StatKind::MaxAp:
        attrs.max_ap = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::Power:
        attrs.power = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::Defense:
        attrs.defense = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::Agility:
        attrs.agility = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::Intelligence:
        attrs.intelligence = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::Luck:
        attrs.luck = std::max<i64>(kMinResolvedStatValue, round_i64(value));
        break;
    case StatKind::CritRate:
        attrs.crit_rate = std::max(kMinResolvedRatePct, value);
        break;
    case StatKind::Evasion:
        attrs.evasion = std::max(kMinResolvedRatePct, value);
        break;
    case StatKind::Accuracy:
        attrs.accuracy = std::max(kMinResolvedRatePct, value);
        break;
    case StatKind::Count:
        break;
    }
}

void collect_entity_modifiers(const entt::registry& reg, entt::entity owner,
                              core::SmallVector<StatModifier, kInlineCollectedModCapacity>& out_mods) {
    if (const auto* inline_list = reg.try_get<StatModifierList>(owner)) {
        for (const StatModifier& mod : inline_list->items) {
            out_mods.push_back(mod);
        }
    }
    const auto view = reg.view<const StatModifier>();
    for (const auto [mod_entity, mod] : view.each()) {
        (void)mod_entity;
        if (mod.owner == owner) {
            out_mods.push_back(mod);
        }
    }
}

[[nodiscard]] f64 apply_modifiers_for_stat(f64 base_value, StatKind kind, Span<const StatModifier> mods) noexcept {
    f64 flat = 0.0;
    f64 pct_add = 0.0;
    f64 pct_mul = kUnitFactor;
    Opt<f64> override_val;
    i32 override_prio = std::numeric_limits<i32>::min();

    for (const StatModifier& mod : mods) {
        if (mod.stat != kind) continue;
        switch (mod.op) {
        case ModifierOp::Flat:
            flat += mod.value;
            break;
        case ModifierOp::PercentAdd:
            pct_add += mod.value;
            break;
        case ModifierOp::PercentMul:
            pct_mul *= (kUnitFactor + (mod.value * kPercentToUnitScale));
            break;
        case ModifierOp::Override:
            if (!override_val || mod.priority >= override_prio) {
                override_val = mod.value;
                override_prio = mod.priority;
            }
            break;
        }
    }
    if (override_val) return *override_val;
    return (base_value + flat) * (kUnitFactor + (pct_add * kPercentToUnitScale)) * pct_mul;
}

} // namespace

f64 BaseAttributes::get(StatKind kind) const noexcept {
    return read_stat_fields(*this, kind);
}

void BaseAttributes::set(StatKind kind, f64 value) noexcept {
    write_stat_fields(*this, kind, value);
}

f64 ResolvedAttributes::get(StatKind kind) const noexcept {
    return read_stat_fields(*this, kind);
}

void ResolvedAttributes::set(StatKind kind, f64 value) noexcept {
    write_stat_fields(*this, kind, value);
}

void register_stat_reactors(entt::registry& reg) {
    if (reg.ctx().contains<StatReactorTag>()) return;
    reg.ctx().emplace<StatReactorTag>();

    sim::observe_construct<BaseAttributes>(reg, kStatsDirtyReactiveId);
    sim::observe_update<BaseAttributes>(reg, kStatsDirtyReactiveId);
    sim::observe_destroy<BaseAttributes>(reg, kStatsDirtyReactiveId);

    sim::observe_construct<StatModifierList>(reg, kStatsDirtyReactiveId);
    sim::observe_update<StatModifierList>(reg, kStatsDirtyReactiveId);
    sim::observe_destroy<StatModifierList>(reg, kStatsDirtyReactiveId);

    reg.on_construct<StatModifier>().connect<&on_modifier_signal>();
    reg.on_update<StatModifier>().connect<&on_modifier_signal>();
    reg.on_destroy<StatModifier>().connect<&on_modifier_signal>();
}

void mark_stats_dirty(entt::registry& reg, entt::entity entity) {
    if (entity == entt::null || !reg.valid(entity)) return;
    auto& dirty = sim::reactive_storage(reg, kStatsDirtyReactiveId);
    if (!dirty.contains(entity)) {
        dirty.push(entity);
    }
}

entt::entity attach_modifier(entt::registry& reg, entt::entity owner, const StatModifier& mod) {
    if (owner == entt::null || !reg.valid(owner)) return entt::null;
    StatModifier attached = mod;
    attached.owner = owner;
    const entt::entity mod_entity = reg.create();
    reg.emplace<StatModifier>(mod_entity, attached);
    mark_stats_dirty(reg, owner);
    return mod_entity;
}

void detach_modifiers_by_source(entt::registry& reg, entt::entity owner, core::StrID source_id) {
    if (owner == entt::null || !reg.valid(owner)) return;

    if (reg.all_of<StatModifierList>(owner)) {
        reg.patch<StatModifierList>(owner, [source_id](StatModifierList& list) {
            usize write = 0u;
            for (usize read = 0u; read < list.items.size(); ++read) {
                if (list.items[read].source_id != source_id) {
                    if (write != read) {
                        list.items[write] = list.items[read];
                    }
                    ++write;
                }
            }
            list.items.resize(write);
        });
    }

    core::SmallVector<entt::entity, kInlineDestroyListCapacity> to_destroy;
    const auto view = reg.view<const StatModifier>();
    for (const auto [mod_entity, mod] : view.each()) {
        if (mod.owner == owner && mod.source_id == source_id) {
            to_destroy.push_back(mod_entity);
        }
    }
    for (const entt::entity mod_entity : to_destroy) {
        reg.destroy(mod_entity);
    }
    mark_stats_dirty(reg, owner);
}

ResolvedAttributes compute_resolved_attributes(const entt::registry& reg, entt::entity entity) {
    ResolvedAttributes resolved{};
    const auto* base = reg.try_get<BaseAttributes>(entity);
    if (base == nullptr) return resolved;

    resolved.level = base->level;
    core::SmallVector<StatModifier, kInlineCollectedModCapacity> mods;
    collect_entity_modifiers(reg, entity, mods);
    std::ranges::sort(mods, [](const StatModifier& a, const StatModifier& b) { return a.priority < b.priority; });

    const auto stat_span = Span<const StatModifier>{mods.data(), mods.size()};
    const auto kind_count = static_cast<usize>(StatKind::Count);
    for (usize i = 0u; i < kind_count; ++i) {
        const auto kind = static_cast<StatKind>(i);
        const f64 final_value = apply_modifiers_for_stat(base->get(kind), kind, stat_span);
        resolved.set(kind, final_value);
    }
    return resolved;
}

i64 effective_stat_value(const entt::registry& reg, i64 raw_value) {
    const auto* cfg = reg.ctx().find<StatScalingConfig>();
    if (cfg == nullptr || cfg->soft_cap <= kUnboundStatCap) {
        return raw_value;
    }
    return sim::eval_effective_stat(raw_value, cfg->soft_cap, cfg->curve);
}

usize resolve_dirty_stats(entt::registry& reg) {
    auto& dirty = sim::reactive_storage(reg, kStatsDirtyReactiveId);
    if (dirty.empty()) return 0u;

    core::SmallVector<entt::entity, kInlineDirtyBatchCapacity> entities;
    for (const entt::entity entity : dirty) {
        entities.push_back(entity);
    }
    dirty.clear();

    usize recomputed = 0u;
    for (const entt::entity entity : entities) {
        if (!reg.valid(entity) || !reg.all_of<BaseAttributes>(entity)) continue;

        ResolvedAttributes next = compute_resolved_attributes(reg, entity);
        if (const auto* existing = reg.try_get<ResolvedAttributes>(entity)) {
            next.revision = existing->revision + 1u;
            reg.patch<ResolvedAttributes>(entity, [&next](ResolvedAttributes& target) { target = next; });
        } else {
            next.revision = 1u;
            reg.emplace<ResolvedAttributes>(entity, next);
        }

        if (reg.all_of<Vitals>(entity)) {
            reg.patch<Vitals>(entity, [&next](Vitals& v) {
                v.hp = std::min(v.hp, next.max_hp);
                v.ap = std::min(v.ap, next.max_ap);
            });
        }
        ++recomputed;
    }
    return recomputed;
}

} // namespace bof3::systems
