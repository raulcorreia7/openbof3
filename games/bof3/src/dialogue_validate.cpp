#include <bof3/dialogue.hpp>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {
namespace {

void diagnose(std::vector<DialogueDiagnostic>& out, DialogueIssue issue, std::string_view node = {},
              std::string_view choice = {}, std::string_view target = {}) {
    out.push_back(
        {.issue = issue, .node = std::string(node), .choice = std::string(choice), .target = std::string(target)});
}

bool node_exists(std::span<const std::string_view> sorted_ids, const std::string& id) {
    return !id.empty() && std::ranges::binary_search(sorted_ids, std::string_view(id));
}

void check_condition_keys(std::vector<DialogueDiagnostic>& out, std::span<const DialogueCondition> conditions,
                          std::string_view node, std::string_view choice) {
    for (const auto& condition : conditions) {
        bool empty = false;
        if (const auto* flag = std::get_if<DialogueFlagCondition>(&condition)) empty = flag->key.empty();
        if (const auto* variable = std::get_if<DialogueVariableCondition>(&condition)) empty = variable->key.empty();
        if (empty) diagnose(out, DialogueIssue::EmptyKey, node, choice);
    }
}

void check_effect_keys(std::vector<DialogueDiagnostic>& out, std::span<const DialogueEffect> effects,
                       std::string_view node, std::string_view choice) {
    for (const auto& effect : effects) {
        bool empty = false;
        if (const auto* flag = std::get_if<DialogueFlagEffect>(&effect)) empty = flag->key.empty();
        if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) empty = variable->key.empty();
        if (empty) diagnose(out, DialogueIssue::EmptyKey, node, choice);
    }
}

void report_duplicates(std::vector<DialogueDiagnostic>& out, std::vector<std::string_view>& ids, DialogueIssue issue,
                       std::string_view node = {}) {
    std::ranges::sort(ids);
    for (usize i = 1; i < ids.size(); ++i) {
        if (!ids[i].empty() && ids[i] == ids[i - 1]) {
            if (issue == DialogueIssue::DuplicateNodeID)
                diagnose(out, issue, ids[i]);
            else
                diagnose(out, issue, node, ids[i]);
        }
    }
}

void validate_line_node(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                        std::string_view node_id, const DialogueLine& line) {
    if (line.text_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node_id);
    if (!node_exists(ids, line.target)) diagnose(out, DialogueIssue::MissingTarget, node_id, {}, line.target);
}

void validate_choice_node(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                          std::string_view node_id, const DialogueChoiceNode& choices) {
    if (choices.prompt_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node_id);
    if (choices.choices.empty()) diagnose(out, DialogueIssue::EmptyChoiceList, node_id);

    std::vector<std::string_view> choice_ids;
    choice_ids.reserve(choices.choices.size());
    for (const auto& choice : choices.choices) {
        if (choice.id.empty())
            diagnose(out, DialogueIssue::EmptyChoiceID, node_id);
        else
            choice_ids.push_back(choice.id);
        if (choice.text_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node_id, choice.id);
        if (!node_exists(ids, choice.target)) {
            diagnose(out, DialogueIssue::MissingTarget, node_id, choice.id, choice.target);
        }
        check_condition_keys(out, choice.conditions, node_id, choice.id);
        check_effect_keys(out, choice.effects, node_id, choice.id);
    }
    report_duplicates(out, choice_ids, DialogueIssue::DuplicateChoiceID, node_id);
}

void validate_branch_node(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                          std::string_view node_id, const DialogueBranch& branch) {
    if (branch.edges.empty()) diagnose(out, DialogueIssue::EmptyBranch, node_id);
    for (const auto& edge : branch.edges) {
        if (!node_exists(ids, edge.target)) diagnose(out, DialogueIssue::MissingTarget, node_id, {}, edge.target);
        check_condition_keys(out, edge.conditions, node_id, {});
        check_effect_keys(out, edge.effects, node_id, {});
    }
}

void validate_node(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                   const DialogueNode& node) {
    if (node.id.empty()) diagnose(out, DialogueIssue::EmptyNodeID);
    if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
        validate_line_node(out, ids, node.id, *line);
    } else if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
        validate_choice_node(out, ids, node.id, *choices);
    } else if (const auto* branch = std::get_if<DialogueBranch>(&node.body)) {
        validate_branch_node(out, ids, node.id, *branch);
    } else if (const auto* end = std::get_if<DialogueEnd>(&node.body); end && end->ending_key.empty()) {
        diagnose(out, DialogueIssue::EmptyEndingKey, node.id);
    }
}

} // namespace

std::vector<DialogueDiagnostic> validate(const DialogueStory& story) {
    std::vector<DialogueDiagnostic> out;
    if (story.id.empty()) diagnose(out, DialogueIssue::EmptyStoryID);

    std::vector<std::string_view> ids;
    ids.reserve(story.nodes.size());
    for (const auto& node : story.nodes) ids.push_back(node.id);
    report_duplicates(out, ids, DialogueIssue::DuplicateNodeID);

    if (story.initial.empty())
        diagnose(out, DialogueIssue::EmptyInitial);
    else if (!node_exists(ids, story.initial))
        diagnose(out, DialogueIssue::MissingInitial, {}, {}, story.initial);

    for (const auto& node : story.nodes) validate_node(out, ids, node);
    return out;
}

} // namespace bof3
