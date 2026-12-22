#include <openbof/modding/prototype_registry.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbof::modding {

namespace {

[[nodiscard]] bool is_identifier_char(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
           ch == '.' || ch == ':' || ch == '/';
}

[[nodiscard]] bool is_valid_identifier(StrView id) noexcept {
    if (id.empty() || id.size() > 128u || id.contains("..")) return false;
    return std::ranges::all_of(id, is_identifier_char);
}

[[nodiscard]] StrView field_type_name(PrototypeFieldType type) noexcept {
    switch (type) {
    case PrototypeFieldType::Any:
        return "any";
    case PrototypeFieldType::Int:
        return "int";
    case PrototypeFieldType::Number:
        return "number";
    case PrototypeFieldType::Bool:
        return "bool";
    case PrototypeFieldType::String:
        return "string";
    case PrototypeFieldType::StringList:
        return "string_list";
    }
    return "any";
}

[[nodiscard]] bool check_numeric_bounds(const FieldRule& rule, f64 num, Str& reason) {
    if (rule.min_value && num < *rule.min_value) {
        reason = "field '" + rule.name + "' below minimum";
        return false;
    }
    if (rule.max_value && num > *rule.max_value) {
        reason = "field '" + rule.name + "' above maximum";
        return false;
    }
    return true;
}

[[nodiscard]] bool matches_int_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* iv = std::get_if<i64>(&val);
    if (iv == nullptr) {
        reason = "expected integer for field '" + rule.name + "'";
        return false;
    }
    return check_numeric_bounds(rule, static_cast<f64>(*iv), reason);
}

[[nodiscard]] bool matches_number_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    f64 num = 0.0;
    if (const auto* fv = std::get_if<f64>(&val)) {
        num = *fv;
    } else if (const auto* iv = std::get_if<i64>(&val)) {
        num = static_cast<f64>(*iv);
    } else {
        reason = "expected number for field '" + rule.name + "'";
        return false;
    }
    if (!std::isfinite(num)) {
        reason = "field '" + rule.name + "' must be finite";
        return false;
    }
    return check_numeric_bounds(rule, num, reason);
}

[[nodiscard]] bool matches_string_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* sv = std::get_if<Str>(&val);
    if (sv == nullptr) {
        reason = "expected string for field '" + rule.name + "'";
        return false;
    }
    if (rule.non_empty && sv->empty()) {
        reason = "field '" + rule.name + "' must not be empty";
        return false;
    }
    return true;
}

[[nodiscard]] bool matches_string_list_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* lv = std::get_if<std::vector<Str>>(&val);
    if (lv == nullptr) {
        reason = "expected string list for field '" + rule.name + "'";
        return false;
    }
    if (rule.non_empty && lv->empty()) {
        reason = "field '" + rule.name + "' must contain at least one entry";
        return false;
    }
    for (const Str& item : *lv) {
        if (item.empty()) {
            reason = "field '" + rule.name + "' contains empty string element";
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool matches_field_rule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    switch (rule.type) {
    case PrototypeFieldType::Any:
        return true;
    case PrototypeFieldType::Int:
        return matches_int_rule(rule, val, reason);
    case PrototypeFieldType::Number:
        return matches_number_rule(rule, val, reason);
    case PrototypeFieldType::Bool:
        if (!std::holds_alternative<bool>(val)) {
            reason = "expected bool for field '" + rule.name + "'";
            return false;
        }
        return true;
    case PrototypeFieldType::String:
        return matches_string_rule(rule, val, reason);
    case PrototypeFieldType::StringList:
        return matches_string_list_rule(rule, val, reason);
    }
    reason = "unsupported schema type " + Str(field_type_name(rule.type));
    return false;
}

} // namespace

std::vector<ValidationIssue> PrototypeRegistry::validate_single(const Prototype& proto) const {
    std::vector<ValidationIssue> issues;
    if (!is_valid_identifier(proto.category)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "category",
                                         "invalid or empty prototype category"});
    }
    if (!is_valid_identifier(proto.id)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                                         "invalid or empty prototype id"});
    }

    if (const auto schema_it = schemas_.find(proto.category); schema_it != schemas_.end()) {
        const PrototypeSchema& schema = schema_it->second;
        ankerl::unordered_dense::set<Str> allowed_fields;
        for (const FieldRule& rule : schema.fields) {
            allowed_fields.insert(rule.name);
            const auto f_it = proto.fields.find(rule.name);
            if (f_it == proto.fields.end()) {
                if (rule.required) {
                    issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, rule.name,
                                                     "missing required field '" + rule.name + "'"});
                }
                continue;
            }
            Str reason;
            if (!matches_field_rule(rule, f_it->second, reason)) {
                issues.push_back(
                    ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, rule.name, std::move(reason)});
            }
        }
        if (!schema.allow_extra_fields) {
            for (const auto& [k, _] : proto.fields) {
                if (!allowed_fields.contains(k)) {
                    issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, k,
                                                     "unknown field '" + k + "' disallowed by strict schema"});
                }
            }
        }
    }

    if (const auto val_it = validators_.find(proto.category); val_it != validators_.end()) {
        for (const ValidatorFn& fn : val_it->second) {
            fn(proto, issues);
        }
    }
    return issues;
}

std::vector<ValidationIssue> PrototypeRegistry::validate_references() const {
    std::vector<ValidationIssue> issues;
    for (const auto& [cat, id_map] : index_) {
        const auto schema_it = schemas_.find(cat);
        if (schema_it == schemas_.end()) continue;
        for (const auto& [id, slot_idx] : id_map) {
            const Prototype& proto = slots_[slot_idx].proto;
            for (const FieldRule& rule : schema_it->second.fields) {
                if (rule.ref_category.empty()) continue;
                const auto f_it = proto.fields.find(rule.name);
                if (f_it == proto.fields.end()) continue;

                auto check_ref = [&](StrView target_id) {
                    if (find(rule.ref_category, target_id) == nullptr) {
                        issues.push_back(
                            ValidationIssue{ValidationSeverity::Error, cat, id, rule.name,
                                            "unresolved reference '" + rule.ref_category + ":" + Str(target_id) + "'"});
                    }
                };

                if (const auto* sv = std::get_if<Str>(&f_it->second)) {
                    check_ref(*sv);
                } else if (const auto* lv = std::get_if<std::vector<Str>>(&f_it->second)) {
                    for (const Str& item : *lv) {
                        check_ref(item);
                    }
                }
            }
        }
    }
    return issues;
}

} // namespace openbof::modding
