#include <engine/base/math.hpp>
#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

namespace {

[[nodiscard]] Opt<f64> ExtractNumeric(const PrototypeValue& v) noexcept {
    if (const auto* fv = std::get_if<f64>(&v)) return *fv;
    if (const auto* iv = std::get_if<i64>(&v)) return static_cast<f64>(*iv);
    return std::nullopt;
}

[[nodiscard]] bool ValuesEqual(const PrototypeValue& a, const PrototypeValue& b) {
    if (a.index() == b.index()) {
        return a == b;
    }
    const auto na = ExtractNumeric(a);
    const auto nb = ExtractNumeric(b);
    if (na && nb) {
        return core::NearlyEqual(*na, *nb);
    }
    return false;
}

[[nodiscard]] bool FieldMatchesValue(const TriggerContext& ctx, StrView field, const PrototypeValue& expected) {
    const auto it = ctx.data.find(field);
    return it != ctx.data.end() && ValuesEqual(it->second, expected);
}

[[nodiscard]] bool FieldMeetsThreshold(const TriggerContext& ctx, StrView field, f64 threshold, bool at_least) {
    const auto it = ctx.data.find(field);
    if (it == ctx.data.end()) return false;
    const auto num = ExtractNumeric(it->second);
    if (!num.has_value()) return false;
    return at_least ? (*num >= threshold) : (*num <= threshold);
}

[[nodiscard]] bool EvaluateAllOf(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return std::ranges::all_of(children, [&](const TriggerCondition& child) { return child.Evaluate(ctx); });
}

[[nodiscard]] bool EvaluateAnyOf(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return std::ranges::any_of(children, [&](const TriggerCondition& child) { return child.Evaluate(ctx); });
}

[[nodiscard]] bool EvaluateNot(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return !children.empty() && !children.front().Evaluate(ctx);
}

[[nodiscard]] bool EvaluateCustom(const TriggerCondition::PredicateFn& fn, const TriggerContext& ctx) {
    return fn && fn(ctx);
}

} // namespace

TriggerCondition TriggerCondition::Always() {
    return TriggerCondition{Kind::Always, {}, {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::FieldExists(Str field_name) {
    return TriggerCondition{Kind::FieldExists, std::move(field_name), {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::FieldEquals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::FieldNotEquals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldNotEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::FieldGte(Str field_name, f64 min_val) {
    return TriggerCondition{Kind::FieldGte, std::move(field_name), {}, min_val, {}, {}};
}

TriggerCondition TriggerCondition::FieldLte(Str field_name, f64 max_val) {
    return TriggerCondition{Kind::FieldLte, std::move(field_name), {}, max_val, {}, {}};
}

TriggerCondition TriggerCondition::AllOf(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AllOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::AnyOf(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AnyOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::Negate(TriggerCondition child) {
    std::vector<TriggerCondition> list;
    list.push_back(std::move(child));
    return TriggerCondition{Kind::Not, {}, {}, 0.0, std::move(list), {}};
}

TriggerCondition TriggerCondition::Custom(PredicateFn fn) {
    return TriggerCondition{Kind::Custom, {}, {}, 0.0, {}, std::move(fn)};
}

bool TriggerCondition::Evaluate(const TriggerContext& ctx) const {
    switch (kind) {
    case Kind::Always:
        return true;
    case Kind::FieldExists:
        return ctx.data.contains(field);
    case Kind::FieldEquals:
        return FieldMatchesValue(ctx, field, expected);
    case Kind::FieldNotEquals:
        return !FieldMatchesValue(ctx, field, expected);
    case Kind::FieldGte:
        return FieldMeetsThreshold(ctx, field, threshold, true);
    case Kind::FieldLte:
        return FieldMeetsThreshold(ctx, field, threshold, false);
    case Kind::AllOf:
        return EvaluateAllOf(children, ctx);
    case Kind::AnyOf:
        return EvaluateAnyOf(children, ctx);
    case Kind::Not:
        return EvaluateNot(children, ctx);
    case Kind::Custom:
        return EvaluateCustom(custom_fn, ctx);
    }
    return false;
}

} // namespace openbof::modding
