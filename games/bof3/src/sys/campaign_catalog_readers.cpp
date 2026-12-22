#include "campaign_catalog_fields.hpp"

namespace bof3::catalog_detail {
namespace {

struct MilestoneRow {
    usize index{};
    std::optional<i64> level;
    std::optional<i64> skill;
};

void insert_milestone_value(const PrototypeRecord& record, std::vector<MilestoneRow>& rows,
                            std::vector<ValidationIssue>& issues, usize index, bool is_level, i64 value) {
    const auto match = std::ranges::find_if(rows, [index](const MilestoneRow& row) { return row.index == index; });
    if (match == rows.end()) {
        MilestoneRow row{};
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
}

std::vector<MilestoneRow> collect_milestone_rows(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    const auto first_level = integer_field(record, "milestone_level", issues);
    const auto first_skill = integer_field(record, "milestone_skill", issues);
    const auto levels = indexed_integers(record, "milestone_level", issues);
    const auto skills = indexed_integers(record, "milestone_skill", issues);

    std::vector<MilestoneRow> rows;
    rows.reserve(levels.size() + skills.size() + 1u);
    if (first_level) insert_milestone_value(record, rows, issues, 0u, true, *first_level);
    if (first_skill) insert_milestone_value(record, rows, issues, 0u, false, *first_skill);
    for (const auto& entry : levels) insert_milestone_value(record, rows, issues, entry.index, true, entry.value);
    for (const auto& entry : skills) insert_milestone_value(record, rows, issues, entry.index, false, entry.value);
    std::ranges::sort(rows, {}, &MilestoneRow::index);
    return rows;
}

void validate_milestone_rows(const PrototypeRecord& record, const std::vector<MilestoneRow>& rows,
                             std::vector<MasterMilestone>& out, std::vector<ValidationIssue>& issues) {
    for (usize i = 0u; i < rows.size(); ++i) {
        const MilestoneRow& row = rows[i];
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

void read_gene_multipliers(const PrototypeRecord& record, DragonGene& gene, std::vector<ValidationIssue>& issues) {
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
}

void read_gene_skills(const PrototypeRecord& record, DragonGene& gene, std::vector<ValidationIssue>& issues) {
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
}

void read_gene_resistances(const PrototypeRecord& record, DragonGene& gene, std::vector<ValidationIssue>& issues) {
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
}

} // namespace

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

Master read_master(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    Master master;
    master.id = record.id;
    if (auto value = string_field(record, "name", issues)) master.name = std::move(*value);
    if (auto value = string_field(record, "description", issues)) master.description = std::move(*value);
    if (auto value = non_negative_int_field(record, "index", issues)) master.index = value;
    master.hp_mod = integer_field(record, "hp_mod", issues).value_or(0);
    master.ap_mod = integer_field(record, "ap_mod", issues).value_or(0);
    master.pwr_mod = integer_field(record, "pwr_mod", issues).value_or(0);
    master.def_mod = integer_field(record, "def_mod", issues).value_or(0);
    master.agl_mod = integer_field(record, "agl_mod", issues).value_or(0);
    master.intel_mod = integer_field(record, "intel_mod", issues).value_or(0);
    const auto rows = collect_milestone_rows(record, issues);
    validate_milestone_rows(record, rows, master.milestones, issues);
    return master;
}

DragonGene read_dragon_gene(const PrototypeRecord& record, std::vector<ValidationIssue>& issues) {
    DragonGene gene;
    gene.id = record.id;
    if (auto value = string_field(record, "name", issues)) gene.name = std::move(*value);
    if (auto value = string_field(record, "description", issues)) gene.description = std::move(*value);
    if (auto value = non_negative_int_field(record, "index", issues)) gene.index = value;
    if (auto value = bool_field(record, "base", issues)) gene.base = *value;
    if (auto value = non_negative_int_field(record, "ap_cost", issues)) gene.ap_cost = *value;
    read_gene_multipliers(record, gene, issues);
    read_gene_skills(record, gene, issues);
    read_gene_resistances(record, gene, issues);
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
    if (auto value = non_negative_int_field(record, "level", issues)) member.level = value;
    if (auto value = non_negative_int_field(record, "exp", issues)) member.exp = *value;
    return member;
}

} // namespace bof3::catalog_detail
