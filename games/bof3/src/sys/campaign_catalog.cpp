#include "campaign_catalog.hpp"

#include <openbof3/modding/prototype_luau.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3 {
namespace {

using engine::sim::PrototypeDb;
using engine::sim::PrototypeRecord;
using openbof3::sdk::modding::Prototype;
using openbof3::sdk::modding::PrototypeBatch;
using openbof3::sdk::modding::PrototypeFieldType;
using openbof3::sdk::modding::PrototypeRegistry;
using openbof3::sdk::modding::ValidationIssue;
using openbof3::sdk::modding::ValidationSeverity;

constexpr StrView kMasterCategory = "master";
constexpr StrView kDragonGeneCategory = "dragon_gene";
constexpr StrView kPartyMemberCategory = "party_member";
constexpr std::array<StrView, 3> kCampaignCategories{kMasterCategory, kDragonGeneCategory, kPartyMemberCategory};

constexpr f64 kMinI64 = -9223372036854775808.0;
constexpr f64 kMaxI64Exclusive = 9223372036854775808.0;

void add_issue(std::vector<ValidationIssue>& issues, const PrototypeRecord& record, StrView field, Str message) {
    issues.push_back({ValidationSeverity::Error, record.category, record.id, Str(field), std::move(message)});
}

bool to_i64(f64 value, i64& out) noexcept {
    if (!std::isfinite(value) || std::trunc(value) != value || value < kMinI64 || value >= kMaxI64Exclusive)
        return false;
    out = static_cast<i64>(value);
    return true;
}

std::optional<i64> integer_field(const PrototypeRecord& record, StrView key, std::vector<ValidationIssue>& issues) {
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

std::optional<f64> number_field(const PrototypeRecord& record, StrView key, std::vector<ValidationIssue>& issues) {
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

std::optional<Str> string_field(const PrototypeRecord& record, StrView key, std::vector<ValidationIssue>& issues) {
    const auto it = record.strings.find(Str(key));
    if (it != record.strings.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.flags.contains(Str(key)))
        add_issue(issues, record, key, "expected text");
    return std::nullopt;
}

std::optional<bool> bool_field(const PrototypeRecord& record, StrView key, std::vector<ValidationIssue>& issues) {
    const auto it = record.flags.find(Str(key));
    if (it != record.flags.end()) return it->second;
    if (record.numbers.contains(Str(key)) || record.strings.contains(Str(key)))
        add_issue(issues, record, key, "expected a boolean");
    return std::nullopt;
}

bool parse_index_suffix(StrView key, StrView prefix, usize& index) noexcept {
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
                                             std::vector<ValidationIssue>& issues) {
    std::vector<IndexedInteger> values;
    for (const auto& [key, number] : record.numbers) {
        usize index{};
        if (!parse_index_suffix(key, prefix, index)) continue;
        i64 value{};
        if (!to_i64(number, value)) {
            add_issue(issues, record, key, "expected a whole number");
            continue;
        }
        values.push_back({index, value});
    }
    for (const auto& [key, _] : record.strings) {
        usize ignored{};
        if (parse_index_suffix(key, prefix, ignored)) add_issue(issues, record, key, "expected a whole number");
    }
    for (const auto& [key, _] : record.flags) {
        usize ignored{};
        if (parse_index_suffix(key, prefix, ignored)) add_issue(issues, record, key, "expected a whole number");
    }
    std::ranges::sort(values, {}, &IndexedInteger::index);
    return values;
}

void append_milestones(const PrototypeRecord& record, std::vector<MasterMilestone>& out,
                       std::vector<ValidationIssue>& issues) {
    const auto first_level = integer_field(record, "milestone_level", issues);
    const auto first_skill = integer_field(record, "milestone_skill", issues);
    const auto levels = indexed_integers(record, "milestone_level", issues);
    const auto skills = indexed_integers(record, "milestone_skill", issues);

    struct Row {
        usize index{};
        std::optional<i64> level;
        std::optional<i64> skill;
    };
    std::vector<Row> rows;
    rows.reserve(levels.size() + skills.size() + 1u);

    const auto insert = [&](usize index, bool is_level, i64 value) {
        const auto match = std::ranges::find_if(rows, [index](const Row& row) { return row.index == index; });
        if (match == rows.end()) {
            Row row{};
            row.index = index;
            if (is_level)
                row.level = value;
            else
                row.skill = value;
            rows.push_back(row);
            return;
        }
        auto& slot = is_level ? match->level : match->skill;
        if (slot) {
            add_issue(issues, record, is_level ? "milestone_level" : "milestone_skill",
                      "duplicate milestone index " + std::to_string(index));
            return;
        }
        slot = value;
    };

    if (first_level) insert(0u, true, *first_level);
    if (first_skill) insert(0u, false, *first_skill);
    for (const auto& entry : levels) insert(entry.index, true, entry.value);
    for (const auto& entry : skills) insert(entry.index, false, entry.value);

    std::ranges::sort(rows, {}, &Row::index);
    for (usize i = 0u; i < rows.size(); ++i) {
        const Row& row = rows[i];
        if (row.index != i) {
            add_issue(issues, record, "milestone_level", "milestone entries must be contiguous from 0");
            return;
        }
        if (!row.level || !row.skill) {
            add_issue(issues, record, row.level ? "milestone_skill" : "milestone_level",
                      "milestone_level and milestone_skill must appear together");
            continue;
        }
        if (*row.level < 0) {
            add_issue(issues, record, "milestone_level", "must not be negative");
            continue;
        }
        if (*row.skill < 0) {
            add_issue(issues, record, "milestone_skill", "must not be negative");
            continue;
        }
        out.push_back({*row.level, *row.skill});
    }
}

Master read_master(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    Master master;
    master.id = record.id;
    if (auto value = string_field(record, "name", issues)) master.name = std::move(*value);
    if (auto value = string_field(record, "description", issues)) master.description = std::move(*value);
    if (auto value = integer_field(record, "index", issues)) {
        if (*value < 0)
            add_issue(issues, record, "index", "must not be negative");
        else
            master.index = *value;
    }
    master.hp_mod = integer_field(record, "hp_mod", issues).value_or(0);
    master.ap_mod = integer_field(record, "ap_mod", issues).value_or(0);
    master.pwr_mod = integer_field(record, "pwr_mod", issues).value_or(0);
    master.def_mod = integer_field(record, "def_mod", issues).value_or(0);
    master.agl_mod = integer_field(record, "agl_mod", issues).value_or(0);
    master.intel_mod = integer_field(record, "intel_mod", issues).value_or(0);
    append_milestones(record, master.milestones, issues);
    return master;
}

DragonGene read_dragon_gene(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    DragonGene gene;
    gene.id = record.id;
    if (auto value = string_field(record, "name", issues)) gene.name = std::move(*value);
    if (auto value = string_field(record, "description", issues)) gene.description = std::move(*value);
    if (auto value = integer_field(record, "index", issues)) {
        if (*value < 0)
            add_issue(issues, record, "index", "must not be negative");
        else
            gene.index = *value;
    }
    if (auto value = bool_field(record, "base", issues)) gene.base = *value;
    if (auto value = integer_field(record, "ap_cost", issues)) {
        if (*value < 0)
            add_issue(issues, record, "ap_cost", "must not be negative");
        else
            gene.ap_cost = *value;
    }

    const auto multiplier = [&](StrView key, f64 fallback) -> f64 {
        const auto value = number_field(record, key, issues);
        if (!value) return fallback;
        if (*value < 0.0) {
            add_issue(issues, record, key, "must not be negative");
            return fallback;
        }
        return *value;
    };
    gene.hp_mult = multiplier("hp_mult", gene.hp_mult);
    gene.pwr_mult = multiplier("pwr_mult", gene.pwr_mult);
    gene.def_mult = multiplier("def_mult", gene.def_mult);
    gene.agl_mult = multiplier("agl_mult", gene.agl_mult);
    gene.intel_mult = multiplier("intel_mult", gene.intel_mult);

    for (const auto& entry : indexed_integers(record, "skill", issues)) {
        if (entry.index != gene.skills.size()) {
            add_issue(issues, record, "skill_" + std::to_string(entry.index),
                      "skill entries must be contiguous from 0");
            break;
        }
        if (entry.value < 0) {
            add_issue(issues, record, "skill_" + std::to_string(entry.index), "must not be negative");
            continue;
        }
        gene.skills.push_back(entry.value);
    }
    for (const auto& entry : indexed_integers(record, "resistance", issues)) {
        if (std::cmp_greater(entry.index, std::numeric_limits<i64>::max())) {
            add_issue(issues, record, "resistance_" + std::to_string(entry.index), "element index is too large");
            continue;
        }
        if (entry.value < 0) {
            add_issue(issues, record, "resistance_" + std::to_string(entry.index), "must not be negative");
            continue;
        }
        gene.resistances.push_back({static_cast<i64>(entry.index), entry.value});
    }
    return gene;
}

PartyMemberPrototype read_party_member(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    PartyMemberPrototype member;
    member.id = record.id;
    if (auto value = string_field(record, "master", issues)) {
        if (value->empty())
            add_issue(issues, record, "master", "must not be empty");
        else
            member.master = std::move(*value);
    }
    if (auto value = integer_field(record, "level", issues)) {
        if (*value < 0)
            add_issue(issues, record, "level", "must not be negative");
        else
            member.level = *value;
    }
    if (auto value = integer_field(record, "exp", issues)) {
        if (*value < 0)
            add_issue(issues, record, "exp", "must not be negative");
        else
            member.exp = *value;
    }
    return member;
}

Prototype to_prototype(const PrototypeRecord& record) {
    Prototype proto;
    proto.category = record.category;
    proto.id = record.id;
    proto.source_mod = record.writers.empty() ? Str{"retail"} : record.writers.back();
    for (const auto& [key, value] : record.numbers) {
        i64 whole{};
        if (to_i64(value, whole))
            proto.set(key, whole);
        else
            proto.set(key, value);
    }
    for (const auto& [key, value] : record.strings) proto.set(key, value);
    for (const auto& [key, value] : record.flags) proto.set(key, value);
    return proto;
}

} // namespace

const Master* CampaignCatalog::find_master(StrView id) const noexcept {
    const auto it = std::ranges::find_if(masters, [id](const Master& master) { return StrView{master.id} == id; });
    return it == masters.end() ? nullptr : &*it;
}

const DragonGene* CampaignCatalog::find_dragon_gene(StrView id) const noexcept {
    const auto it = std::ranges::find_if(dragon_genes, [id](const DragonGene& gene) { return StrView{gene.id} == id; });
    return it == dragon_genes.end() ? nullptr : &*it;
}

const PartyMemberPrototype* CampaignCatalog::find_party_member(StrView id) const noexcept {
    const auto it = std::ranges::find_if(party_members,
                                         [id](const PartyMemberPrototype& member) { return StrView{member.id} == id; });
    return it == party_members.end() ? nullptr : &*it;
}

bool CampaignCatalog::empty() const noexcept {
    return masters.empty() && dragon_genes.empty() && party_members.empty();
}

void register_campaign_catalog_schemas(PrototypeRegistry& prototypes) {
    prototypes.register_schema({"master",
                                {
                                    {"name", PrototypeFieldType::String, false, {}, {}, true, {}},
                                    {"description", PrototypeFieldType::String, false, {}, {}, false, {}},
                                    {"index", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                    {"hp_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                    {"ap_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                    {"pwr_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                    {"def_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                    {"agl_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                    {"intel_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                },
                                true});
    prototypes.register_schema({"dragon_gene",
                                {
                                    {"name", PrototypeFieldType::String, false, {}, {}, true, {}},
                                    {"description", PrototypeFieldType::String, false, {}, {}, false, {}},
                                    {"index", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                    {"base", PrototypeFieldType::Bool, false, {}, {}, false, {}},
                                    {"ap_cost", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                    {"hp_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                    {"pwr_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                    {"def_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                    {"agl_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                    {"intel_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                },
                                true});
    prototypes.register_schema({"party_member",
                                {
                                    {"master", PrototypeFieldType::String, false, {}, {}, true, {}},
                                    {"level", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                    {"exp", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                },
                                false});
}

std::expected<void, CampaignCatalogIssues> seed_campaign_catalog(const engine::sim::PrototypeDb& existing,
                                                                 PrototypeRegistry& prototypes) {
    PrototypeBatch batch;
    for (const StrView category : kCampaignCategories) {
        for (const Str& id : existing.ids(category)) {
            const auto* record = existing.find(category, id);
            if (!record) continue;
            batch.definitions.push_back(to_prototype(*record));
        }
    }
    auto applied = prototypes.apply(std::move(batch));
    if (!applied) return std::unexpected(std::move(applied.error()));
    return {};
}

usize merge_campaign_catalog(const PrototypeRegistry& prototypes, engine::sim::PrototypeDb& catalog) {
    engine::sim::PrototypeDb staged;
    openbof3::sdk::modding::export_to_luau_db(prototypes, staged);
    usize merged{};
    for (const StrView category : kCampaignCategories) {
        for (const Str& id : staged.ids(category)) {
            const auto* record = staged.find(category, id);
            if (!record) continue;
            Str writer;
            if (const auto* proto = prototypes.find(category, id); proto && !proto->source_mod.empty())
                writer = proto->source_mod;
            catalog.upsert(*record, writer);
            ++merged;
        }
    }
    return merged;
}

std::expected<CampaignCatalog, CampaignCatalogIssues> import_campaign_catalog(const engine::sim::PrototypeDb& catalog) {
    CampaignCatalog result;
    std::vector<ValidationIssue> issues;
    for (const Str& id : catalog.ids(kMasterCategory)) {
        if (const auto* record = catalog.find(kMasterCategory, id))
            result.masters.push_back(read_master(*record, issues));
    }
    for (const Str& id : catalog.ids(kDragonGeneCategory)) {
        if (const auto* record = catalog.find(kDragonGeneCategory, id))
            result.dragon_genes.push_back(read_dragon_gene(*record, issues));
    }
    for (const Str& id : catalog.ids(kPartyMemberCategory)) {
        if (const auto* record = catalog.find(kPartyMemberCategory, id))
            result.party_members.push_back(read_party_member(*record, issues));
    }
    if (!issues.empty()) return std::unexpected(std::move(issues));
    return result;
}

std::expected<CampaignCatalog, CampaignCatalogIssues> import_campaign_catalog(const PrototypeRegistry& prototypes) {
    engine::sim::PrototypeDb staged;
    openbof3::sdk::modding::export_to_luau_db(prototypes, staged);
    return import_campaign_catalog(staged);
}

} // namespace bof3
