#include <bof3/systems/party/stats.hpp>
#include <engine/core/math/scalar.hpp>

#include <algorithm>
#include <limits>

namespace bof3::party {

namespace {

constexpr i64 kMinResolvedMaxHp = 1;
constexpr i64 kMinResolvedStatValue = 0;
constexpr f64 kMinResolvedRatePct = 0.0;
constexpr f64 kPercentToUnitScale = 0.01;
constexpr f64 kUnitFactor = 1.0;
constexpr usize kInlineCollectedModCapacity = 16u;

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
        attrs.max_hp = std::max<i64>(kMinResolvedMaxHp, ::core::math::RoundI64(value));
        break;
    case StatKind::MaxAp:
        attrs.max_ap = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
        break;
    case StatKind::Power:
        attrs.power = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
        break;
    case StatKind::Defense:
        attrs.defense = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
        break;
    case StatKind::Agility:
        attrs.agility = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
        break;
    case StatKind::Intelligence:
        attrs.intelligence = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
        break;
    case StatKind::Luck:
        attrs.luck = std::max<i64>(kMinResolvedStatValue, ::core::math::RoundI64(value));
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

usize StatModifierList::RemoveBySource(core::StrID source_id) noexcept {
    usize write = 0u;
    usize removed = 0u;
    for (usize read = 0u; read < items.size(); ++read) {
        if (items[read].source_id == source_id) {
            ++removed;
            continue;
        }
        if (write != read) {
            items[write] = items[read];
        }
        ++write;
    }
    while (items.size() > write) {
        items.pop_back();
    }
    return removed;
}

f64 ResolvedAttributes::get(StatKind kind) const noexcept {
    return ReadStatFields(*this, kind);
}

void ResolvedAttributes::Set(StatKind kind, f64 value) noexcept {
    WriteStatFields(*this, kind, value);
}

void AttachModifier(StatModifierList& list, bool& dirty_stats, const StatModifier& mod) {
    list.Add(mod);
    dirty_stats = true;
}

usize DetachModifiersBySource(StatModifierList& list, bool& dirty_stats, core::StrID source_id) {
    const usize removed = list.RemoveBySource(source_id);
    dirty_stats = true;
    return removed;
}

ResolvedAttributes ComputeResolvedAttributes(const BaseAttributes& base, Span<const StatModifier> mods,
                                             u64 next_revision) {
    ResolvedAttributes resolved{};
    resolved.level = base.level;
    resolved.revision = next_revision;

    core::SmallVector<StatModifier, kInlineCollectedModCapacity> sorted_mods;
    sorted_mods.reserve(mods.size());
    for (const StatModifier& mod : mods) {
        sorted_mods.push_back(mod);
    }
    std::ranges::sort(sorted_mods,
                      [](const StatModifier& a, const StatModifier& b) { return a.priority < b.priority; });

    const auto stat_span = Span<const StatModifier>{sorted_mods.data(), sorted_mods.size()};
    const auto kind_count = ::core::ToIndex(StatKind::Count);
    for (usize i = 0u; i < kind_count; ++i) {
        const auto kind = static_cast<StatKind>(i);
        const f64 final_value = ApplyModifiersForStat(base.get(kind), kind, stat_span);
        resolved.Set(kind, final_value);
    }
    return resolved;
}

ResolvedAttributes ComputeResolvedAttributes(const BaseAttributes& base, const StatModifierList& mods,
                                             u64 next_revision) {
    return ComputeResolvedAttributes(base, Span<const StatModifier>{mods.items.data(), mods.items.size()},
                                     next_revision);
}

i64 EffectiveStatValue(const StatScalingConfig* cfg, i64 raw_value) noexcept {
    if (cfg == nullptr || cfg->soft_cap <= kUnboundStatCap) {
        return raw_value;
    }
    return sim::EvalEffectiveStat(raw_value, cfg->soft_cap, cfg->curve);
}

void ResolveStats(const BaseAttributes& base, const StatModifierList& mods, ResolvedAttributes& out_resolved,
                  Vitals* vitals, bool* dirty_stats) {
    const u64 next_rev = out_resolved.revision + 1u;
    out_resolved = ComputeResolvedAttributes(base, mods, next_rev);
    if (vitals != nullptr) {
        vitals->hp = std::min(vitals->hp, out_resolved.max_hp);
        vitals->ap = std::min(vitals->ap, out_resolved.max_ap);
    }
    if (dirty_stats != nullptr) {
        *dirty_stats = false;
    }
}

} // namespace bof3::party
