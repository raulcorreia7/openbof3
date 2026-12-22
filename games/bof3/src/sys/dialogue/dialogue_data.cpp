#include "dialogue_data.hpp"

#include "dialogue_toml_internal.hpp"

namespace bof3 {
namespace {

using namespace dialogue_toml;

constexpr std::string_view kRootPath = "dialogue";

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
    return parse_array_entries<DialogueChoice>(**array_result, child_path(path, "choices"), parse_choice);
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
    return parse_array_entries<DialogueBranchEdge>(**array_result, child_path(path, "edges"), parse_edge);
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
    case DialogueIssue::EmptyStoryID:
        return "empty story id";
    case DialogueIssue::EmptyNodeID:
        return "empty node id";
    case DialogueIssue::DuplicateNodeID:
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
    case DialogueIssue::EmptyChoiceID:
        return "empty choice id";
    case DialogueIssue::DuplicateChoiceID:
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
    auto nodes = parse_array_entries<DialogueNode>(**nodes_result, child_path(kRootPath, "nodes"), parse_node);
    if (!nodes) return std::unexpected(std::move(nodes.error()));

    DialogueStory story{.id = std::move(*id), .initial = std::move(*initial), .nodes = std::move(*nodes)};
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
