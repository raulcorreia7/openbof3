#include "dialogue_toml_internal.hpp"

namespace bof3::dialogue_toml {
namespace {

enum class TargetKind : u8 { Flag, Variable, Chapter };

std::expected<TargetKind, Error> SelectTargetKind(const toml::table& table, std::string_view path,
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

std::expected<DialogueCompare, Error> ParseCompare(const toml::table& table, std::string_view path) {
    auto text = OptionalString(table, "compare", path, "equal");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "equal") return DialogueCompare::Equal;
    if (*text == "not_equal") return DialogueCompare::NotEqual;
    if (*text == "less") return DialogueCompare::Less;
    if (*text == "less_equal") return DialogueCompare::LessEqual;
    if (*text == "greater") return DialogueCompare::Greater;
    if (*text == "greater_equal") return DialogueCompare::GreaterEqual;
    return std::unexpected(ChildPath(path, "compare") + ": unknown comparison '" + *text + "'");
}

std::expected<DialogueFlagOp, Error> ParseFlagOp(const toml::table& table, std::string_view path) {
    auto text = OptionalString(table, "op", path, "set");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "set") return DialogueFlagOp::Set;
    if (*text == "clear") return DialogueFlagOp::Clear;
    if (*text == "toggle") return DialogueFlagOp::Toggle;
    return std::unexpected(ChildPath(path, "op") + ": unknown flag operation '" + *text + "'");
}

std::expected<DialogueVariableOp, Error> ParseVariableOp(const toml::table& table, std::string_view path) {
    auto text = OptionalString(table, "op", path, "set");
    if (!text) return std::unexpected(std::move(text.error()));
    if (*text == "set") return DialogueVariableOp::Set;
    if (*text == "add") return DialogueVariableOp::Add;
    if (*text == "subtract") return DialogueVariableOp::Subtract;
    return std::unexpected(ChildPath(path, "op") + ": unknown variable operation '" + *text + "'");
}

std::expected<DialogueCondition, Error> ParseFlagCondition(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"flag", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = RequiredString(table, "flag", path);
    if (!key) return std::unexpected(std::move(key.error()));
    bool value = true;
    if (const auto* node = table.get("value")) {
        auto parsed = BooleanValue(*node, ChildPath(path, "value"));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        value = *parsed;
    }
    return DialogueCondition{DialogueFlagCondition{.key = std::move(*key), .value = value}};
}

std::expected<DialogueCondition, Error> ParseVariableCondition(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"variable", "compare", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = RequiredString(table, "variable", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto compare = ParseCompare(table, path);
    if (!compare) return std::unexpected(std::move(compare.error()));
    auto value = RequiredInteger(table, "value", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueCondition{DialogueVariableCondition{.key = std::move(*key), .compare = *compare, .value = *value}};
}

std::expected<DialogueCondition, Error> ParseChapterCondition(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"chapter", "compare"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto value = RequiredInteger(table, "chapter", path);
    if (!value) return std::unexpected(std::move(value.error()));
    auto compare = ParseCompare(table, path);
    if (!compare) return std::unexpected(std::move(compare.error()));
    return DialogueCondition{DialogueChapterCondition{.compare = *compare, .value = *value}};
}

std::expected<DialogueCondition, Error> ParseCondition(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto target = SelectTargetKind(*table, path, "condition");
    if (!target) return std::unexpected(std::move(target.error()));
    if (*target == TargetKind::Flag) return ParseFlagCondition(*table, path);
    if (*target == TargetKind::Variable) return ParseVariableCondition(*table, path);
    return ParseChapterCondition(*table, path);
}

std::expected<DialogueEffect, Error> ParseFlagEffect(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"flag", "op"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = RequiredString(table, "flag", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto op = ParseFlagOp(table, path);
    if (!op) return std::unexpected(std::move(op.error()));
    return DialogueEffect{DialogueFlagEffect{.key = std::move(*key), .op = *op}};
}

std::expected<DialogueEffect, Error> ParseVariableEffect(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"variable", "op", "value"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto key = RequiredString(table, "variable", path);
    if (!key) return std::unexpected(std::move(key.error()));
    auto op = ParseVariableOp(table, path);
    if (!op) return std::unexpected(std::move(op.error()));
    auto value = RequiredInteger(table, "value", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueEffect{DialogueVariableEffect{.key = std::move(*key), .op = *op, .value = *value}};
}

std::expected<DialogueEffect, Error> ParseChapterEffect(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"chapter"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto value = RequiredInteger(table, "chapter", path);
    if (!value) return std::unexpected(std::move(value.error()));
    return DialogueEffect{DialogueChapterEffect{.value = *value}};
}

std::expected<DialogueEffect, Error> ParseEffect(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto target = SelectTargetKind(*table, path, "effect");
    if (!target) return std::unexpected(std::move(target.error()));
    if (*target == TargetKind::Flag) return ParseFlagEffect(*table, path);
    if (*target == TargetKind::Variable) return ParseVariableEffect(*table, path);
    return ParseChapterEffect(*table, path);
}

} // namespace

std::expected<std::vector<DialogueCondition>, Error> ParseConditions(const toml::table& table, std::string_view path) {
    const auto* node = table.get("conditions");
    if (!node) return std::vector<DialogueCondition>{};
    const auto where = ChildPath(path, "conditions");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");
    return ParseArrayEntries<DialogueCondition>(*array, where, ParseCondition);
}

std::expected<std::vector<DialogueEffect>, Error> ParseEffects(const toml::table& table, std::string_view path) {
    const auto* node = table.get("effects");
    if (!node) return std::vector<DialogueEffect>{};
    const auto where = ChildPath(path, "effects");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");
    return ParseArrayEntries<DialogueEffect>(*array, where, ParseEffect);
}

} // namespace bof3::dialogue_toml
