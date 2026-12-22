#include <engine/base/math.hpp>
#include <openbof/modding/trigger_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

namespace {

[[nodiscard]] Opt<f64> extract_numeric(const PrototypeValue& v) noexcept {
    if (const auto* fv = std::get_if<f64>(&v)) return *fv;
    if (const auto* iv = std::get_if<i64>(&v)) return static_cast<f64>(*iv);
    return std::nullopt;
}

[[nodiscard]] bool values_equal(const PrototypeValue& a, const PrototypeValue& b) {
    if (a.index() == b.index()) {
        return a == b;
    }
    const auto na = extract_numeric(a);
    const auto nb = extract_numeric(b);
    if (na && nb) {
        return core::nearly_equal(*na, *nb);
    }
    return false;
}

[[nodiscard]] bool field_matches_value(const TriggerContext& ctx, StrView field, const PrototypeValue& expected) {
    const auto it = ctx.data.find(field);
    return it != ctx.data.end() && values_equal(it->second, expected);
}

[[nodiscard]] bool field_meets_threshold(const TriggerContext& ctx, StrView field, f64 threshold, bool at_least) {
    const auto it = ctx.data.find(field);
    if (it == ctx.data.end()) return false;
    const auto num = extract_numeric(it->second);
    if (!num.has_value()) return false;
    return at_least ? (*num >= threshold) : (*num <= threshold);
}

[[nodiscard]] bool evaluate_all_of(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return std::ranges::all_of(children, [&](const TriggerCondition& child) { return child.evaluate(ctx); });
}

[[nodiscard]] bool evaluate_any_of(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return std::ranges::any_of(children, [&](const TriggerCondition& child) { return child.evaluate(ctx); });
}

[[nodiscard]] bool evaluate_not(const std::vector<TriggerCondition>& children, const TriggerContext& ctx) {
    return !children.empty() && !children.front().evaluate(ctx);
}

[[nodiscard]] bool evaluate_custom(const TriggerCondition::PredicateFn& fn, const TriggerContext& ctx) {
    return fn && fn(ctx);
}

} // namespace

TriggerCondition TriggerCondition::always() {
    return TriggerCondition{Kind::Always, {}, {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_exists(Str field_name) {
    return TriggerCondition{Kind::FieldExists, std::move(field_name), {}, 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_equals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_not_equals(Str field_name, PrototypeValue value) {
    return TriggerCondition{Kind::FieldNotEquals, std::move(field_name), std::move(value), 0.0, {}, {}};
}

TriggerCondition TriggerCondition::field_gte(Str field_name, f64 min_val) {
    return TriggerCondition{Kind::FieldGte, std::move(field_name), {}, min_val, {}, {}};
}

TriggerCondition TriggerCondition::field_lte(Str field_name, f64 max_val) {
    return TriggerCondition{Kind::FieldLte, std::move(field_name), {}, max_val, {}, {}};
}

TriggerCondition TriggerCondition::all_of(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AllOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::any_of(std::vector<TriggerCondition> conditions) {
    return TriggerCondition{Kind::AnyOf, {}, {}, 0.0, std::move(conditions), {}};
}

TriggerCondition TriggerCondition::negate(TriggerCondition child) {
    std::vector<TriggerCondition> list;
    list.push_back(std::move(child));
    return TriggerCondition{Kind::Not, {}, {}, 0.0, std::move(list), {}};
}

TriggerCondition TriggerCondition::custom(PredicateFn fn) {
    return TriggerCondition{Kind::Custom, {}, {}, 0.0, {}, std::move(fn)};
}

bool TriggerCondition::evaluate(const TriggerContext& ctx) const {
    switch (kind) {
    case Kind::Always:
        return true;
    case Kind::FieldExists:
        return ctx.data.contains(field);
    case Kind::FieldEquals:
        return field_matches_value(ctx, field, expected);
    case Kind::FieldNotEquals:
        return !field_matches_value(ctx, field, expected);
    case Kind::FieldGte:
        return field_meets_threshold(ctx, field, threshold, true);
    case Kind::FieldLte:
        return field_meets_threshold(ctx, field, threshold, false);
    case Kind::AllOf:
        return evaluate_all_of(children, ctx);
    case Kind::AnyOf:
        return evaluate_any_of(children, ctx);
    case Kind::Not:
        return evaluate_not(children, ctx);
    case Kind::Custom:
        return evaluate_custom(custom_fn, ctx);
    }
    return false;
}

} // namespace openbof::modding
