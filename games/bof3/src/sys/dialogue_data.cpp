#include "dialogue_data.hpp"

#include <algorithm>
#include <expected>
#include <initializer_list>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

using Error = std::string;

constexpr std::string_view kRootPath = "dialogue";

std::string child_path(std::string_view parent, std::string_view key) {
    return std::string(parent) + "." + std::string(key);
}

std::string element_path(std::string_view parent, usize index) {
    return std::string(parent) + "[" + std::to_string(index) + "]";
}

std::expected<void, Error> reject_unknown_keys(const toml::table& table, std::string_view path,
                                               std::initializer_list<std::string_view> allowed) {
    for (const auto& entry : table) {
        const auto key = entry.first.str();
        if (std::ranges::find(allowed, key) == allowed.end()) {
            return std::unexpected(std::string(path) + ": unknown key '" + std::string(key) + "'");
        }
    }
    return {};
}

std::expected<std::string, Error> string_value(const toml::node& node, std::string_view where) {
    if (!node.is_string()) return std::unexpected(std::string(where) + ": expected a string");
    return std::string{*node.value_exact<std::string_view>()};
}

std::expected<i64, Error> integer_value(const toml::node& node, std::string_view where) {
    if (!node.is_integer()) return std::unexpected(std::string(where) + ": expected an integer");
    return *node.value_exact<i64>();
}

std::expected<bool, Error> boolean_value(const toml::node& node, std::string_view where) {
    if (!node.is_boolean()) return std::unexpected(std::string(where) + ": expected a boolean");
    return *node.value_exact<bool>();
}

std::expected<std::string, Error> required_string(const toml::table& table, std::string_view key,
                                                  std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    return string_value(*node, child_path(path, key));
}

std::expected<i64, Error> required_integer(const toml::table& table, std::string_view key, std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    return integer_value(*node, child_path(path, key));
}

std::expected<std::string, Error> optional_string(const toml::table& table, std::string_view key, std::string_view path,
                                                  std::string_view fallback = {}) {
    const auto* node = table.get(key);
    if (!node) return std::string(fallback);
    return string_value(*node, child_path(path, key));
}

std::expected<const toml::array*, Error> required_array(const toml::table& table, std::string_view key,
                                                        std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    if (const auto* array = node->as_array()) return array;
    return std::unexpected(child_path(path, key) + ": expected an array");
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

    const bool has_flag = table->contains("flag");
    const bool has_variable = table->contains("variable");
    const bool has_chapter = table->contains("chapter");
    const u32 selectors = static_cast<u32>(has_flag) + static_cast<u32>(has_variable) + static_cast<u32>(has_chapter);
    if (selectors != 1) {
        return std::unexpected(std::string(path) +
                               ": condition requires exactly one of 'flag', 'variable' or 'chapter'");
    }
    if (has_flag) return parse_flag_condition(*table, path);
    if (has_variable) return parse_variable_condition(*table, path);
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

    const bool has_flag = table->contains("flag");
    const bool has_variable = table->contains("variable");
    const bool has_chapter = table->contains("chapter");
    const u32 selectors = static_cast<u32>(has_flag) + static_cast<u32>(has_variable) + static_cast<u32>(has_chapter);
    if (selectors != 1) {
        return std::unexpected(std::string(path) + ": effect requires exactly one of 'flag', 'variable' or 'chapter'");
    }
    if (has_flag) return parse_flag_effect(*table, path);
    if (has_variable) return parse_variable_effect(*table, path);
    return parse_chapter_effect(*table, path);
}

std::expected<std::vector<DialogueCondition>, Error> parse_conditions(const toml::table& table, std::string_view path) {
    const auto* node = table.get("conditions");
    if (!node) return std::vector<DialogueCondition>{};
    const auto where = child_path(path, "conditions");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");

    std::vector<DialogueCondition> conditions;
    conditions.reserve(array->size());
    for (usize i = 0; i < array->size(); ++i) {
        auto parsed = parse_condition((*array)[i], element_path(where, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        conditions.push_back(std::move(*parsed));
    }
    return conditions;
}

std::expected<std::vector<DialogueEffect>, Error> parse_effects(const toml::table& table, std::string_view path) {
    const auto* node = table.get("effects");
    if (!node) return std::vector<DialogueEffect>{};
    const auto where = child_path(path, "effects");
    const auto* array = node->as_array();
    if (!array) return std::unexpected(where + ": expected an array");

    std::vector<DialogueEffect> effects;
    effects.reserve(array->size());
    for (usize i = 0; i < array->size(); ++i) {
        auto parsed = parse_effect((*array)[i], element_path(where, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        effects.push_back(std::move(*parsed));
    }
    return effects;
}

std::expected<DialogueChoice, Error> parse_choice(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    if (auto keys = reject_unknown_keys(*table, path, {"id", "text", "next", "conditions", "effects"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = required_string(*table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto text = required_string(*table, "text", path);
    if (!text) return std::unexpected(std::move(text.error()));
    auto next = required_string(*table, "next", path);
    if (!next) return std::unexpected(std::move(next.error()));
    auto conditions = parse_conditions(*table, path);
    if (!conditions) return std::unexpected(std::move(conditions.error()));
    auto effects = parse_effects(*table, path);
    if (!effects) return std::unexpected(std::move(effects.error()));
    return DialogueChoice{.id = std::move(*id),
                          .text_key = std::move(*text),
                          .conditions = std::move(*conditions),
                          .effects = std::move(*effects),
                          .target = std::move(*next)};
}

std::expected<std::vector<DialogueChoice>, Error> parse_choices(const toml::table& table, std::string_view path) {
    auto array_result = required_array(table, "choices", path);
    if (!array_result) return std::unexpected(std::move(array_result.error()));
    const auto* array = *array_result;
    const auto where = child_path(path, "choices");

    std::vector<DialogueChoice> choices;
    choices.reserve(array->size());
    for (usize i = 0; i < array->size(); ++i) {
        auto parsed = parse_choice((*array)[i], element_path(where, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        choices.push_back(std::move(*parsed));
    }
    return choices;
}

std::expected<DialogueBranchEdge, Error> parse_edge(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    if (auto keys = reject_unknown_keys(*table, path, {"target", "conditions", "effects"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto target = required_string(*table, "target", path);
    if (!target) return std::unexpected(std::move(target.error()));
    auto conditions = parse_conditions(*table, path);
    if (!conditions) return std::unexpected(std::move(conditions.error()));
    auto effects = parse_effects(*table, path);
    if (!effects) return std::unexpected(std::move(effects.error()));
    return DialogueBranchEdge{
        .conditions = std::move(*conditions), .effects = std::move(*effects), .target = std::move(*target)};
}

std::expected<std::vector<DialogueBranchEdge>, Error> parse_edges(const toml::table& table, std::string_view path) {
    auto array_result = required_array(table, "edges", path);
    if (!array_result) return std::unexpected(std::move(array_result.error()));
    const auto* array = *array_result;
    const auto where = child_path(path, "edges");

    std::vector<DialogueBranchEdge> edges;
    edges.reserve(array->size());
    for (usize i = 0; i < array->size(); ++i) {
        auto parsed = parse_edge((*array)[i], element_path(where, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        edges.push_back(std::move(*parsed));
    }
    return edges;
}

std::expected<DialogueNode, Error> parse_line_node(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"id", "kind", "speaker", "text", "next"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = required_string(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto speaker = optional_string(table, "speaker", path);
    if (!speaker) return std::unexpected(std::move(speaker.error()));
    auto text = required_string(table, "text", path);
    if (!text) return std::unexpected(std::move(text.error()));
    auto next = required_string(table, "next", path);
    if (!next) return std::unexpected(std::move(next.error()));
    return DialogueNode{
        .id = std::move(*id),
        .body =
            DialogueLine{.speaker_key = std::move(*speaker), .text_key = std::move(*text), .target = std::move(*next)}};
}

std::expected<DialogueNode, Error> parse_choice_node(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"id", "kind", "prompt", "choices"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = required_string(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto prompt = required_string(table, "prompt", path);
    if (!prompt) return std::unexpected(std::move(prompt.error()));
    auto choices = parse_choices(table, path);
    if (!choices) return std::unexpected(std::move(choices.error()));
    return DialogueNode{.id = std::move(*id),
                        .body = DialogueChoiceNode{.prompt_key = std::move(*prompt), .choices = std::move(*choices)}};
}

std::expected<DialogueNode, Error> parse_branch_node(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"id", "kind", "edges"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = required_string(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto edges = parse_edges(table, path);
    if (!edges) return std::unexpected(std::move(edges.error()));
    return DialogueNode{.id = std::move(*id), .body = DialogueBranch{.edges = std::move(*edges)}};
}

std::expected<DialogueNode, Error> parse_end_node(const toml::table& table, std::string_view path) {
    if (auto keys = reject_unknown_keys(table, path, {"id", "kind", "ending"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = required_string(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto ending = required_string(table, "ending", path);
    if (!ending) return std::unexpected(std::move(ending.error()));
    return DialogueNode{.id = std::move(*id), .body = DialogueEnd{.ending_key = std::move(*ending)}};
}

std::expected<DialogueNode, Error> parse_node(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto kind = required_string(*table, "kind", path);
    if (!kind) return std::unexpected(std::move(kind.error()));
    if (*kind == "line") return parse_line_node(*table, path);
    if (*kind == "choice") return parse_choice_node(*table, path);
    if (*kind == "branch") return parse_branch_node(*table, path);
    if (*kind == "end") return parse_end_node(*table, path);
    return std::unexpected(child_path(path, "kind") + ": unknown node kind '" + *kind + "'");
}

std::string issue_text(DialogueIssue issue) {
    switch (issue) {
    case DialogueIssue::EmptyStoryId:
        return "empty story id";
    case DialogueIssue::EmptyNodeId:
        return "empty node id";
    case DialogueIssue::DuplicateNodeId:
        return "duplicate node id";
    case DialogueIssue::EmptyInitial:
        return "empty initial node";
    case DialogueIssue::MissingInitial:
        return "missing initial node";
    case DialogueIssue::EmptyTextKey:
        return "empty text key";
    case DialogueIssue::EmptyKey:
        return "empty condition or effect key";
    case DialogueIssue::EmptyChoiceList:
        return "empty choice list";
    case DialogueIssue::EmptyChoiceId:
        return "empty choice id";
    case DialogueIssue::DuplicateChoiceId:
        return "duplicate choice id";
    case DialogueIssue::EmptyBranch:
        return "empty branch";
    case DialogueIssue::MissingTarget:
        return "missing target node";
    case DialogueIssue::EmptyEndingKey:
        return "empty ending key";
    }
    return "dialogue validation error";
}

std::string diagnostic_text(const DialogueDiagnostic& diagnostic) {
    std::string out = issue_text(diagnostic.issue);
    if (!diagnostic.node.empty()) out += " in node '" + diagnostic.node + "'";
    if (!diagnostic.choice.empty()) out += " choice '" + diagnostic.choice + "'";
    if (!diagnostic.target.empty()) out += " target '" + diagnostic.target + "'";
    return out;
}

std::string validation_text(const std::vector<DialogueDiagnostic>& diagnostics) {
    std::string out = "dialogue: ";
    for (usize i = 0; i < diagnostics.size(); ++i) {
        if (i != 0) out += "; ";
        out += diagnostic_text(diagnostics[i]);
    }
    return out;
}

std::expected<DialogueStory, Error> parse_story(const toml::table& root) {
    if (auto keys = reject_unknown_keys(root, kRootPath, {"version", "id", "initial", "nodes"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto version = required_integer(root, "version", kRootPath);
    if (!version) return std::unexpected(std::move(version.error()));
    if (*version != 1) {
        return std::unexpected("dialogue: unsupported dialogue schema version " + std::to_string(*version) +
                               " (expected 1)");
    }
    auto id = required_string(root, "id", kRootPath);
    if (!id) return std::unexpected(std::move(id.error()));
    auto initial = required_string(root, "initial", kRootPath);
    if (!initial) return std::unexpected(std::move(initial.error()));
    auto nodes_result = required_array(root, "nodes", kRootPath);
    if (!nodes_result) return std::unexpected(std::move(nodes_result.error()));
    const auto* nodes_array = *nodes_result;

    const auto nodes_path = child_path(kRootPath, "nodes");
    std::vector<DialogueNode> nodes;
    nodes.reserve(nodes_array->size());
    for (usize i = 0; i < nodes_array->size(); ++i) {
        auto parsed = parse_node((*nodes_array)[i], element_path(nodes_path, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        nodes.push_back(std::move(*parsed));
    }

    DialogueStory story{.id = std::move(*id), .initial = std::move(*initial), .nodes = std::move(nodes)};
    const auto diagnostics = validate(story);
    if (!diagnostics.empty()) return std::unexpected(validation_text(diagnostics));
    return story;
}

} // namespace

std::expected<DialogueStory, std::string> parse_dialogue(std::string_view source) {
    toml::table root;
    try {
        root = toml::parse(source);
    } catch (const toml::parse_error& error) {
        return std::unexpected("dialogue: malformed TOML: " + std::string(error.description()));
    }
    return parse_story(root);
}

} // namespace bof3
