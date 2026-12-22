#include "dialogue_toml_internal.hpp"

namespace bof3::dialogue_toml {
namespace {

enum class TargetKind : u8 { Flag, Variable, Chapter };

std::expected<TargetKind, Error> select_target_kind(const toml::table& table, std::string_view path,
                                                    std::string_view noun) {
    const bool has_flag = table.contains("flag");
    const bool has_variable = table.contains("variable");
    const bool has_chapter = table.contains("chapter");
    const u32 selectors = static_cast<u32>(has_flag) + static_cast<u32>(has_variable) + static_cast<u32>(has_chapter);
    if (selectors != 1) {
        return std::unexpected(std::string(path) + ": " + std::string(noun) +
                               " requires exactly one of 'flag', 'variable' or 'chapter'");
    }
    if (has_flag) return TargetKind::Flag;
    if (has_variable) return TargetKind::Variable;
    return TargetKind::Chapter;
}

std::expected<DialogueCompare, Error> parse_compare(const toml::table& table, std::string_view path) {
    auto text = optional_string(table, "compare", path, "equal");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "equal") return DialogueCompare::Equal;
    if (*text == "not_equal") return DialogueCompare::NotEqual;
    if (*text == "less") return DialogueCompare::Less;
    if (*text == "less_equal") return DialogueCompare::LessEqual;
    if (*text == "greater") return DialogueCompare::Greater;
    if (*text == "greater_equal") return DialogueCompare::GreaterEqual;
    return std::unexpected(child_path(path, "compare") + ": unknown comparison '" + *text + "'");
}

std::expected<DialogueFlagOp, Error> parse_flag_op(const toml::table& table, std::string_view path) {
    auto text = optional_string(table, "op", path, "set");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "set") return DialogueFlagOp::Set;
    if (*text == "clear") return DialogueFlagOp::Clear;
    if (*text == "toggle") return DialogueFlagOp::Toggle;
    return std::unexpected(child_path(path, "op") + ": unknown flag operation '" + *text + "'");
}

std::expected<DialogueVariableOp, Error> parse_variable_op(const toml::table& table, std::string_view path) {
    auto text = optional_string(table, "op", path, "set");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "set") return DialogueVariableOp::Set;
    if (*text == "add") return DialogueVariableOp::Add;
    if (*text == "subtract") return DialogueVariableOp::Subtract;
    return std::unexpected(child_path(path, "op") + ": unknown variable operation '" + *text + "'");
}

std::expected<DialogueCondition, Error> parse_flag_condition(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"flag", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = required_string(table, "flag", path);
    if (!key) return std::unexpected(std::move(key.error()));
    bool value = true;
    if (const auto* node = table.get("value")) {
        auto parsed = boolean_value(*node, child_path(path, "value"));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        value = *parsed;
    }
    return DialogueCondition{DialogueFlagCondition{.key = std::move(*key), .value = value}};
}

std::expected<DialogueCondition, Error> parse_variable_condition(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"variable", "compare", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = required_string(table, "variable", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto compare = parse_compare(table, path);
    if (!compare) return std::unexpected(std::move(compare.error()));
    auto value = required_integer(table, "value", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueCondition{DialogueVariableCondition{.key = std::move(*key), .compare = *compare, .value = *value}};
}

std::expected<DialogueCondition, Error> parse_chapter_condition(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"chapter", "compare"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto value = required_integer(table, "chapter", path);
    if (!value) return std::unexpected(std::move(value.error()));
    auto compare = parse_compare(table, path);
    if (!compare) return std::unexpected(std::move(compare.error()));
    return DialogueCondition{DialogueChapterCondition{.compare = *compare, .value = *value}};
}

std::expected<DialogueCondition, Error> parse_condition(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto target = select_target_kind(*table, path, "condition");
    if (!target) return std::unexpected(std::move(target.error()));
    if (*target == TargetKind::Flag) return parse_flag_condition(*table, path);
    if (*target == TargetKind::Variable) return parse_variable_condition(*table, path);
    return parse_chapter_condition(*table, path);
}

std::expected<DialogueEffect, Error> parse_flag_effect(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"flag", "op"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = required_string(table, "flag", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto op = parse_flag_op(table, path);
    if (!op) return std::unexpected(std::move(op.error()));
    return DialogueEffect{DialogueFlagEffect{.key = std::move(*key), .op = *op}};
}

std::expected<DialogueEffect, Error> parse_variable_effect(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"variable", "op", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = required_string(table, "variable", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto op = parse_variable_op(table, path);
    if (!op) return std::unexpected(std::move(op.error()));
    auto value = required_integer(table, "value", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueEffect{DialogueVariableEffect{.key = std::move(*key), .op = *op, .value = *value}};
}

std::expected<DialogueEffect, Error> parse_chapter_effect(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"chapter"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto value = required_integer(table, "chapter", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueEffect{DialogueChapterEffect{.value = *value}};
}

std::expected<DialogueEffect, Error> parse_effect(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto target = select_target_kind(*table, path, "effect");
    if (!target) return std::unexpected(std::move(target.error()));
    if (*target == TargetKind::Flag) return parse_flag_effect(*table, path);
    if (*target == TargetKind::Variable) return parse_variable_effect(*table, path);
    return parse_chapter_effect(*table, path);
}

} // namespace

std::expected<std::vector<DialogueCondition>, Error> parse_conditions(const toml::table& table, std::string_view path) {
    const auto* node = table.get("conditions");
    if (!node) return std::vector<DialogueCondition>{};
    const auto where = child_path(path, "conditions");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");
    return parse_array_entries<DialogueCondition>(*array, where, parse_condition);
}

std::expected<std::vector<DialogueEffect>, Error> parse_effects(const toml::table& table, std::string_view path) {
    const auto* node = table.get("effects");
    if (!node) return std::vector<DialogueEffect>{};
    const auto where = child_path(path, "effects");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");
    return parse_array_entries<DialogueEffect>(*array, where, parse_effect);
}

} // namespace bof3::dialogue_toml
