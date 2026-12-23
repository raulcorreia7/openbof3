#include "dialogue_data.hpp"

#include "dialogue_toml_internal.hpp"

namespace bof3 {
namespace {

using namespace dialogue_toml;

constexpr std::string_view kRootPath = "dialogue";

std::expected<DialogueChoice, Error> ParseChoice(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    if (auto keys = RejectUnknownKeys(*table, path, {"id", "text", "next", "conditions", "effects"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = RequiredString(*table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto text = RequiredString(*table, "text", path);
    if (!text) return std::unexpected(std::move(text.error()));
    auto next = RequiredString(*table, "next", path);
    if (!next) return std::unexpected(std::move(next.error()));
    auto conditions = ParseConditions(*table, path);
    if (!conditions) return std::unexpected(std::move(conditions.error()));
    auto effects = ParseEffects(*table, path);
    if (!effects) return std::unexpected(std::move(effects.error()));
    return DialogueChoice{.id = std::move(*id),
                          .text_key = std::move(*text),
                          .conditions = std::move(*conditions),
                          .effects = std::move(*effects),
                          .target = std::move(*next)};
}

std::expected<std::vector<DialogueChoice>, Error> ParseChoices(const toml::table& table, std::string_view path) {
    auto array_result = RequiredArray(table, "choices", path);
    if (!array_result) return std::unexpected(std::move(array_result.error()));
    return ParseArrayEntries<DialogueChoice>(**array_result, ChildPath(path, "choices"), ParseChoice);
}

std::expected<DialogueBranchEdge, Error> ParseEdge(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    if (auto keys = RejectUnknownKeys(*table, path, {"target", "conditions", "effects"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto target = RequiredString(*table, "target", path);
    if (!target) return std::unexpected(std::move(target.error()));
    auto conditions = ParseConditions(*table, path);
    if (!conditions) return std::unexpected(std::move(conditions.error()));
    auto effects = ParseEffects(*table, path);
    if (!effects) return std::unexpected(std::move(effects.error()));
    return DialogueBranchEdge{
        .conditions = std::move(*conditions), .effects = std::move(*effects), .target = std::move(*target)};
}

std::expected<std::vector<DialogueBranchEdge>, Error> ParseEdges(const toml::table& table, std::string_view path) {
    auto array_result = RequiredArray(table, "edges", path);
    if (!array_result) return std::unexpected(std::move(array_result.error()));
    return ParseArrayEntries<DialogueBranchEdge>(**array_result, ChildPath(path, "edges"), ParseEdge);
}

std::expected<DialogueNode, Error> ParseLineNode(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"id", "kind", "speaker", "text", "next"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = RequiredString(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto speaker = OptionalString(table, "speaker", path);
    if (!speaker) return std::unexpected(std::move(speaker.error()));
    auto text = RequiredString(table, "text", path);
    if (!text) return std::unexpected(std::move(text.error()));
    auto next = RequiredString(table, "next", path);
    if (!next) return std::unexpected(std::move(next.error()));
    return DialogueNode{
        .id = std::move(*id),
        .body =
            DialogueLine{.speaker_key = std::move(*speaker), .text_key = std::move(*text), .target = std::move(*next)}};
}

std::expected<DialogueNode, Error> ParseChoiceNode(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"id", "kind", "prompt", "choices"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = RequiredString(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto prompt = RequiredString(table, "prompt", path);
    if (!prompt) return std::unexpected(std::move(prompt.error()));
    auto choices = ParseChoices(table, path);
    if (!choices) return std::unexpected(std::move(choices.error()));
    return DialogueNode{.id = std::move(*id),
                        .body = DialogueChoiceNode{.prompt_key = std::move(*prompt), .choices = std::move(*choices)}};
}

std::expected<DialogueNode, Error> ParseBranchNode(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"id", "kind", "edges"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = RequiredString(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto edges = ParseEdges(table, path);
    if (!edges) return std::unexpected(std::move(edges.error()));
    return DialogueNode{.id = std::move(*id), .body = DialogueBranch{.edges = std::move(*edges)}};
}

std::expected<DialogueNode, Error> ParseEndNode(const toml::table& table, std::string_view path) {
    if (auto keys = RejectUnknownKeys(table, path, {"id", "kind", "ending"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto id = RequiredString(table, "id", path);
    if (!id) return std::unexpected(std::move(id.error()));
    auto ending = RequiredString(table, "ending", path);
    if (!ending) return std::unexpected(std::move(ending.error()));
    return DialogueNode{.id = std::move(*id), .body = DialogueEnd{.ending_key = std::move(*ending)}};
}

std::expected<DialogueNode, Error> ParseNode(const toml::node& node, std::string_view path) {
    const auto* table = node.as_table();
    if (!table) return std::unexpected(std::string(path) + ": expected a table");
    auto kind = RequiredString(*table, "kind", path);
    if (!kind) return std::unexpected(std::move(kind.error()));
    if (*kind == "line") return ParseLineNode(*table, path);
    if (*kind == "choice") return ParseChoiceNode(*table, path);
    if (*kind == "branch") return ParseBranchNode(*table, path);
    if (*kind == "end") return ParseEndNode(*table, path);
    return std::unexpected(ChildPath(path, "kind") + ": unknown node kind '" + *kind + "'");
}

std::string IssueText(DialogueIssue issue) {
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

std::string DiagnosticText(const DialogueDiagnostic& diagnostic) {
    std::string out = IssueText(diagnostic.issue);
    if (!diagnostic.node.empty()) out += " in node '" + diagnostic.node + "'";
    if (!diagnostic.choice.empty()) out += " choice '" + diagnostic.choice + "'";
    if (!diagnostic.target.empty()) out += " target '" + diagnostic.target + "'";
    return out;
}

std::string ValidationText(const std::vector<DialogueDiagnostic>& diagnostics) {
    std::string out = "dialogue: ";
    for (usize i = 0; i < diagnostics.size(); ++i) {
        if (i != 0) out += "; ";
        out += DiagnosticText(diagnostics[i]);
    }
    return out;
}

std::expected<DialogueStory, Error> ParseStory(const toml::table& root) {
    if (auto keys = RejectUnknownKeys(root, kRootPath, {"version", "id", "initial", "nodes"}); !keys) {
        return std::unexpected(std::move(keys.error()));
    }
    auto version = RequiredInteger(root, "version", kRootPath);
    if (!version) return std::unexpected(std::move(version.error()));
    if (*version != 1) {
        return std::unexpected("dialogue: unsupported dialogue schema version " + std::to_string(*version) +
                               " (expected 1)");
    }
    auto id = RequiredString(root, "id", kRootPath);
    if (!id) return std::unexpected(std::move(id.error()));
    auto initial = RequiredString(root, "initial", kRootPath);
    if (!initial) return std::unexpected(std::move(initial.error()));
    auto nodes_result = RequiredArray(root, "nodes", kRootPath);
    if (!nodes_result) return std::unexpected(std::move(nodes_result.error()));
    auto nodes = ParseArrayEntries<DialogueNode>(**nodes_result, ChildPath(kRootPath, "nodes"), ParseNode);
    if (!nodes) return std::unexpected(std::move(nodes.error()));

    DialogueStory story{.id = std::move(*id), .initial = std::move(*initial), .nodes = std::move(*nodes)};
    const auto diagnostics = Validate(story);
    if (!diagnostics.empty()) return std::unexpected(ValidationText(diagnostics));
    return story;
}

} // namespace

std::expected<DialogueStory, std::string> ParseDialogue(std::string_view source) {
    toml::table root;
    try {
        root = toml::parse(source);
    } catch (const toml::parse_error& error) {
        return std::unexpected("dialogue: malformed TOML: " + std::string(error.description()));
    }
    return ParseStory(root);
}

} // namespace bof3
