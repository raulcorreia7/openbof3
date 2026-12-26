#include <bof3/systems/party/stats.hpp>
#include <engine/sim/dirty_set.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace bof3::party {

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

[[nodiscard]] i64 RoundI64(f64 value) noexcept {
    return static_cast<i64>(std::llround(value));
}

void OnModifierSignal(sim::EntityStore& reg, sim::Entity mod_entity) {
    if (const auto* mod = reg.try_get<StatModifier>(mod_entity)) {
        if (mod->owner != sim::kNullEntity && reg.valid(mod->owner)) {
            MarkStatsDirty(reg, mod->owner);
        }
    }
}

[[nodiscard]] f64 ReadStatFields(const auto& attrs, StatKind kind) noexcept {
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

void WriteStatFields(auto& attrs, StatKind kind, f64 value) noexcept {
    switch (kind) {
    case StatKind::MaxHp:
        attrs.max_hp = std::max<i64>(kMinResolvedMaxHp, RoundI64(value));
        break;
    case StatKind::MaxAp:
        attrs.max_ap = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
        break;
    case StatKind::Power:
        attrs.power = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
        break;
    case StatKind::Defense:
        attrs.defense = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
        break;
    case StatKind::Agility:
        attrs.agility = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
        break;
    case StatKind::Intelligence:
        attrs.intelligence = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
        break;
    case StatKind::Luck:
        attrs.luck = std::max<i64>(kMinResolvedStatValue, RoundI64(value));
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

void CollectEntityModifiers(const sim::EntityStore& reg, sim::Entity owner,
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

[[nodiscard]] f64 ApplyModifiersForStat(f64 base_value, StatKind kind, Span<const StatModifier> mods) noexcept {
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
    return ReadStatFields(*this, kind);
}

void BaseAttributes::Set(StatKind kind, f64 value) noexcept {
    WriteStatFields(*this, kind, value);
}

f64 ResolvedAttributes::get(StatKind kind) const noexcept {
    return ReadStatFields(*this, kind);
}

void ResolvedAttributes::Set(StatKind kind, f64 value) noexcept {
    WriteStatFields(*this, kind, value);
}

void RegisterStatReactors(sim::EntityStore& reg) {
    if (reg.ctx().contains<StatReactorTag>()) return;
    reg.ctx().emplace<StatReactorTag>();

    sim::ObserveConstruct<BaseAttributes>(reg, kStatsDirtyReactiveId);
    sim::ObserveUpdate<BaseAttributes>(reg, kStatsDirtyReactiveId);
    sim::ObserveDestroy<BaseAttributes>(reg, kStatsDirtyReactiveId);

    sim::ObserveConstruct<StatModifierList>(reg, kStatsDirtyReactiveId);
    sim::ObserveUpdate<StatModifierList>(reg, kStatsDirtyReactiveId);
    sim::ObserveDestroy<StatModifierList>(reg, kStatsDirtyReactiveId);

    auto& dirty_reg = reg.ctx().get<sim::DirtySetRegistry>();
    dirty_reg.signals.push_back(reg.on_construct<StatModifier>().Connect<&OnModifierSignal>());
    dirty_reg.signals.push_back(reg.on_update<StatModifier>().Connect<&OnModifierSignal>());
    dirty_reg.signals.push_back(reg.on_destroy<StatModifier>().Connect<&OnModifierSignal>());
}

void MarkStatsDirty(sim::EntityStore& reg, sim::Entity entity) {
    if (entity == sim::kNullEntity || !reg.valid(entity)) return;
    auto& dirty = sim::GetDirtySet(reg, kStatsDirtyReactiveId);
    dirty.Push(entity);
}

sim::Entity AttachModifier(sim::EntityStore& reg, sim::Entity owner, const StatModifier& mod) {
    if (owner == sim::kNullEntity || !reg.valid(owner)) return sim::kNullEntity;
    StatModifier attached = mod;
    attached.owner = owner;
    const sim::Entity mod_entity = reg.create();
    reg.emplace<StatModifier>(mod_entity, attached);
    MarkStatsDirty(reg, owner);
    return mod_entity;
}

void DetachModifiersBySource(sim::EntityStore& reg, sim::Entity owner, core::StrID source_id) {
    if (owner == sim::kNullEntity || !reg.valid(owner)) return;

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

    core::SmallVector<sim::Entity, kInlineDestroyListCapacity> to_destroy;
    const auto view = reg.view<const StatModifier>();
    for (const auto [mod_entity, mod] : view.each()) {
        if (mod.owner == owner && mod.source_id == source_id) {
            to_destroy.push_back(mod_entity);
        }
    }
    for (const sim::Entity mod_entity : to_destroy) {
        reg.destroy(mod_entity);
    }
    MarkStatsDirty(reg, owner);
}

ResolvedAttributes ComputeResolvedAttributes(const sim::EntityStore& reg, sim::Entity entity) {
    ResolvedAttributes resolved{};
    const auto* base = reg.try_get<BaseAttributes>(entity);
    if (base == nullptr) return resolved;

    resolved.level = base->level;
    core::SmallVector<StatModifier, kInlineCollectedModCapacity> mods;
    CollectEntityModifiers(reg, entity, mods);
    std::ranges::sort(mods, [](const StatModifier& a, const StatModifier& b) { return a.priority < b.priority; });

    const auto stat_span = Span<const StatModifier>{mods.data(), mods.size()};
    const auto kind_count = static_cast<usize>(StatKind::Count);
    for (usize i = 0u; i < kind_count; ++i) {
        const auto kind = static_cast<StatKind>(i);
        const f64 final_value = ApplyModifiersForStat(base->get(kind), kind, stat_span);
        resolved.Set(kind, final_value);
    }
    return resolved;
}

i64 EffectiveStatValue(const sim::EntityStore& reg, i64 raw_value) {
    const auto* cfg = reg.ctx().find<StatScalingConfig>();
    if (cfg == nullptr || cfg->soft_cap <= kUnboundStatCap) {
        return raw_value;
    }
    return sim::EvalEffectiveStat(raw_value, cfg->soft_cap, cfg->curve);
}

usize ResolveDirtyStats(sim::EntityStore& reg) {
    auto& dirty = sim::GetDirtySet(reg, kStatsDirtyReactiveId);
    if (dirty.Empty()) return 0u;

    core::SmallVector<sim::Entity, kInlineDirtyBatchCapacity> entities;
    for (const sim::Entity entity : dirty) {
        entities.push_back(entity);
    }
    dirty.Clear();

    usize recomputed = 0u;
    for (const sim::Entity entity : entities) {
        if (!reg.valid(entity) || !reg.all_of<BaseAttributes>(entity)) continue;

        ResolvedAttributes next = ComputeResolvedAttributes(reg, entity);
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

} // namespace bof3::party
