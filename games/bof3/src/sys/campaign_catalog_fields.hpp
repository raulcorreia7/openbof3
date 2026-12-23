#pragma once

#include "campaign_catalog.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace bof3::catalog_detail {

using openbof::modding::ValidationIssue;
using openbof::modding::ValidationSeverity;
using sim::PrototypeRecord;

inline constexpr StrView kMasterCategory = "master";
inline constexpr StrView kDragonGeneCategory = "dragon_gene";
inline constexpr StrView kPartyMemberCategory = "party_member";
inline constexpr StrView kCampaignCategories[]{kMasterCategory, kDragonGeneCategory, kPartyMemberCategory};

inline constexpr f64 kMinI64 = -9223372036854775808.0;
inline constexpr f64 kMaxI64Exclusive = 9223372036854775808.0;

inline void AddIssue(std::vector<ValidationIssue>& issues, const PrototypeRecord& record, StrView field, Str message) {
    issues.push_back({ValidationSeverity::Error, record.category, record.id, Str(field), std::move(message)});
}

inline bool ToI64(f64 value, i64& out) noexcept {
    if (!std::isfinite(value) || std::trunc(value) != value || value < kMinI64 || value >= kMaxI64Exclusive)
        return false;
    out = static_cast<i64>(value);
    return true;
}

inline std::optional<i64> IntegerField(const PrototypeRecord& record, StrView key,
                                       std::vector<ValidationIssue>& issues) {
    const auto it = record.numbers.find(Str(key));
    if (it == record.numbers.end()) {
        if (record.strings.contains(Str(key)) || record.flags.contains(Str(key)))
            AddIssue(issues, record, key, "expected a whole number");
        return std::nullopt;
    }
    i64 value{};
    if (!ToI64(it->second, value)) {
        AddIssue(issues, record, key, "expected a whole number");
        return std::nullopt;
    }
    return value;
}

inline std::optional<i64> NonNegativeIntField(const PrototypeRecord& record, StrView key,
                                              std::vector<ValidationIssue>& issues) {
    auto value = IntegerField(record, key, issues);
    if (value && *value < 0) {
        AddIssue(issues, record, key, "must not be negative");
        return std::nullopt;
    }
    return value;
}

inline std::optional<f64> NumberField(const PrototypeRecord& record, StrView key,
                                      std::vector<ValidationIssue>& issues) {
    const auto it = record.numbers.find(Str(key));
    if (it == record.numbers.end()) {
        if (record.strings.contains(Str(key)) || record.flags.contains(Str(key)))
            AddIssue(issues, record, key, "expected a number");
        return std::nullopt;
    }
    if (!std::isfinite(it->second)) {
        AddIssue(issues, record, key, "expected a finite number");
        return std::nullopt;
    }
    return it->second;
}

inline std::optional<Str> StringField(const PrototypeRecord& record, StrView key,
                                      std::vector<ValidationIssue>& issues) {
    const auto it = record.strings.find(Str(key));
    if (it != record.strings.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.flags.contains(Str(key)))
        AddIssue(issues, record, key, "expected text");
    return std::nullopt;
}

inline std::optional<bool> BoolField(const PrototypeRecord& record, StrView key, std::vector<ValidationIssue>& issues) {
    const auto it = record.flags.find(Str(key));
    if (it != record.flags.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.strings.contains(Str(key)))
        AddIssue(issues, record, key, "expected a boolean");
    return std::nullopt;
}

inline bool ParseIndexSuffix(StrView key, StrView prefix, usize& index) noexcept {
    constexpr usize kDecimalBase = 10u;
    constexpr usize kMaxDecimalDigit = 9u;
    if (!key.starts_with(prefix) || key.size() <= prefix.size() + 1u || key[prefix.size()] != '_') return false;
    usize value{};
    for (const char ch : key.substr(prefix.size() + 1u)) {
        if (ch < '0' || ch > '9') return false;
        if (value > (std::numeric_limits<usize>::max() - kMaxDecimalDigit) / kDecimalBase) return false;
        value = value * kDecimalBase + static_cast<usize>(ch - '0');
    }
    index = value;
    return true;
}

struct IndexedInteger {
    usize index{};
    i64 value{};
};

std::vector<IndexedInteger> IndexedIntegers(const PrototypeRecord& record, StrView prefix,
                                            std::vector<ValidationIssue>& issues);
Master ReadMaster(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);
DragonGene ReadDragonGene(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);
PartyMemberPrototype ReadPartyMember(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);

} // namespace bof3::catalog_detail
