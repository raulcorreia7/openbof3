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

inline void add_issue(std::vector<ValidationIssue>& issues, const PrototypeRecord& record, StrView field, Str message) {
    issues.push_back({ValidationSeverity::Error, record.category, record.id, Str(field), std::move(message)});
}

inline bool to_i64(f64 value, i64& out) noexcept {
    if (!std::isfinite(value) || std::trunc(value) != value || value < kMinI64 || value >= kMaxI64Exclusive)
        return false;
    out = static_cast<i64>(value);
    return true;
}

inline std::optional<i64> integer_field(const PrototypeRecord& record, StrView key,
                                        std::vector<ValidationIssue>& issues) {
    const auto it = record.numbers.find(Str(key));
    if (it == record.numbers.end()) {
        if (record.strings.contains(Str(key)) || record.flags.contains(Str(key)))
            add_issue(issues, record, key, "expected a whole number");
        return std::nullopt;
    }
    i64 value{};
    if (!to_i64(it->second, value)) {
        add_issue(issues, record, key, "expected a whole number");
        return std::nullopt;
    }
    return value;
}

inline std::optional<i64> non_negative_int_field(const PrototypeRecord& record, StrView key,
                                                 std::vector<ValidationIssue>& issues) {
    auto value = integer_field(record, key, issues);
    if (value && *value < 0) {
        add_issue(issues, record, key, "must not be negative");
        return std::nullopt;
    }
    return value;
}

inline std::optional<f64> number_field(const PrototypeRecord& record, StrView key,
                                       std::vector<ValidationIssue>& issues) {
    const auto it = record.numbers.find(Str(key));
    if (it == record.numbers.end()) {
        if (record.strings.contains(Str(key)) || record.flags.contains(Str(key)))
            add_issue(issues, record, key, "expected a number");
        return std::nullopt;
    }
    if (!std::isfinite(it->second)) {
        add_issue(issues, record, key, "expected a finite number");
        return std::nullopt;
    }
    return it->second;
}

inline std::optional<Str> string_field(const PrototypeRecord& record, StrView key,
                                       std::vector<ValidationIssue>& issues) {
    const auto it = record.strings.find(Str(key));
    if (it != record.strings.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.flags.contains(Str(key)))
        add_issue(issues, record, key, "expected text");
    return std::nullopt;
}

inline std::optional<bool> bool_field(const PrototypeRecord& record, StrView key,
                                      std::vector<ValidationIssue>& issues) {
    const auto it = record.flags.find(Str(key));
    if (it != record.flags.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.strings.contains(Str(key)))
        add_issue(issues, record, key, "expected a boolean");
    return std::nullopt;
}

inline bool parse_index_suffix(StrView key, StrView prefix, usize& index) noexcept {
    if (!key.starts_with(prefix) || key.size() <= prefix.size() + 1u || key[prefix.size()] != '_') return false;
    usize value{};
    for (const char ch : key.substr(prefix.size() + 1u)) {
        if (ch < '0' || ch > '9') return false;
        if (value > (std::numeric_limits<usize>::max() - 9u) / 10u) return false;
        value = value * 10u + static_cast<usize>(ch - '0');
    }
    index = value;
    return true;
}

struct IndexedInteger {
    usize index{};
    i64 value{};
};

std::vector<IndexedInteger> indexed_integers(const PrototypeRecord& record, StrView prefix,
                                             std::vector<ValidationIssue>& issues);
Master read_master(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);
DragonGene read_dragon_gene(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);
PartyMemberPrototype read_party_member(const PrototypeRecord& record, std::vector<ValidationIssue>& issues);

} // namespace bof3::catalog_detail
