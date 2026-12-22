#include <openbof/modding/prototype_registry.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace openbof::modding {

namespace {

[[nodiscard]] bool IsIdentifierChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' ||
           ch == '.' || ch == ':' || ch == '/';
}

[[nodiscard]] bool IsValidIdentifier(StrView id) noexcept {
    constexpr usize kMaxIdentifierBytes = 128u;
    if (id.empty() || id.size() > kMaxIdentifierBytes || id.contains("..")) return false;
    return std::ranges::all_of(id, IsIdentifierChar);
}

[[nodiscard]] StrView FieldTypeName(PrototypeFieldType type) noexcept {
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

[[nodiscard]] bool CheckNumericBounds(const FieldRule& rule, f64 num, Str& reason) {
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

[[nodiscard]] bool MatchesIntRule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    const auto* iv = std::get_if<i64>(&val);
    if (iv == nullptr) {
        reason = "expected integer for field '" + rule.name + "'";
        return false;
    }
    return CheckNumericBounds(rule, static_cast<f64>(*iv), reason);
}

[[nodiscard]] bool MatchesNumberRule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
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
    return CheckNumericBounds(rule, num, reason);
}

[[nodiscard]] bool MatchesStringRule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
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

[[nodiscard]] bool MatchesStringListRule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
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

[[nodiscard]] bool MatchesFieldRule(const FieldRule& rule, const PrototypeValue& val, Str& reason) {
    switch (rule.type) {
    case PrototypeFieldType::Any:
        return true;
    case PrototypeFieldType::Int:
        return MatchesIntRule(rule, val, reason);
    case PrototypeFieldType::Number:
        return MatchesNumberRule(rule, val, reason);
    case PrototypeFieldType::Bool:
        if (!std::holds_alternative<bool>(val)) {
            reason = "expected bool for field '" + rule.name + "'";
            return false;
        }
        return true;
    case PrototypeFieldType::String:
        return MatchesStringRule(rule, val, reason);
    case PrototypeFieldType::StringList:
        return MatchesStringListRule(rule, val, reason);
    }
    reason = "unsupported schema type " + Str(FieldTypeName(rule.type));
    return false;
}

} // namespace

std::vector<ValidationIssue> PrototypeRegistry::ValidateSingle(const Prototype& proto) const {
    std::vector<ValidationIssue> issues;
    if (!IsValidIdentifier(proto.category)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "category",
                                         "invalid or empty prototype category"});
    }
    if (!IsValidIdentifier(proto.id)) {
        issues.push_back(ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                                         "invalid or empty prototype id"});
    }

    if (const auto schema_it = m_schemas.find(proto.category); schema_it != m_schemas.end()) {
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
            if (!MatchesFieldRule(rule, f_it->second, reason)) {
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

    if (const auto val_it = m_validators.find(proto.category); val_it != m_validators.end()) {
        for (const ValidatorFn& fn : val_it->second) {
            fn(proto, issues);
        }
    }
    return issues;
}

std::vector<ValidationIssue> PrototypeRegistry::ValidateReferences() const {
    std::vector<ValidationIssue> issues;
    for (const auto& [cat, id_map] : m_index) {
        const auto schema_it = m_schemas.find(cat);
        if (schema_it == m_schemas.end()) continue;
        for (const auto& [id, slot_idx] : id_map) {
            const Prototype& proto = m_slots[slot_idx].proto;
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
