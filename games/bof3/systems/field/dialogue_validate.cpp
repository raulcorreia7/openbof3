#include <bof3/systems/field/dialogue.hpp>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {
namespace {

void Diagnose(std::vector<DialogueDiagnostic>& out, DialogueIssue issue, std::string_view node = {},
              std::string_view choice = {}, std::string_view target = {}) {
    out.push_back(
        {.issue = issue, .node = std::string(node), .choice = std::string(choice), .target = std::string(target)});
}

bool NodeExists(std::span<const std::string_view> sorted_ids, const std::string& id) {
    return !id.empty() && std::ranges::binary_search(sorted_ids, std::string_view(id));
}

template <class Variant, class FlagT, class VarT>
void CheckVariantKeys(std::vector<DialogueDiagnostic>& out, std::span<const Variant> items, std::string_view node,
                      std::string_view choice) {
    for (const auto& item : items) {
        bool empty = false;
        if (const auto* flag = std::get_if<FlagT>(&item)) empty = flag->key.empty();
        if (const auto* variable = std::get_if<VarT>(&item)) empty = variable->key.empty();
        if (empty) Diagnose(out, DialogueIssue::EmptyKey, node, choice);
    }
}

void CheckConditionKeys(std::vector<DialogueDiagnostic>& out, std::span<const DialogueCondition> conditions,
                        std::string_view node, std::string_view choice) {
    CheckVariantKeys<DialogueCondition, DialogueFlagCondition, DialogueVariableCondition>(out, conditions, node,
                                                                                          choice);
}

void CheckEffectKeys(std::vector<DialogueDiagnostic>& out, std::span<const DialogueEffect> effects,
                     std::string_view node, std::string_view choice) {
    CheckVariantKeys<DialogueEffect, DialogueFlagEffect, DialogueVariableEffect>(out, effects, node, choice);
}

void ReportDuplicates(std::vector<DialogueDiagnostic>& out, std::vector<std::string_view>& ids, DialogueIssue issue,
                      std::string_view node = {}) {
    std::ranges::sort(ids);
    for (usize i = 1; i < ids.size(); ++i) {
        if (!ids[i].empty() && ids[i] == ids[i - 1]) {
            if (issue == DialogueIssue::DuplicateNodeID)
                Diagnose(out, issue, ids[i]);
            else
                Diagnose(out, issue, node, ids[i]);
        }
    }
}

void ValidateLineNode(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                      std::string_view node_id, const DialogueLine& line) {
    if (line.text_key.empty()) Diagnose(out, DialogueIssue::EmptyTextKey, node_id);
    if (!NodeExists(ids, line.target)) Diagnose(out, DialogueIssue::MissingTarget, node_id, {}, line.target);
}

void ValidateChoiceNode(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                        std::string_view node_id, const DialogueChoiceNode& choices) {
    if (choices.prompt_key.empty()) Diagnose(out, DialogueIssue::EmptyTextKey, node_id);
    if (choices.choices.empty()) Diagnose(out, DialogueIssue::EmptyChoiceList, node_id);

    std::vector<std::string_view> choice_ids;
    choice_ids.reserve(choices.choices.size());
    for (const auto& choice : choices.choices) {
        if (choice.id.empty())
            Diagnose(out, DialogueIssue::EmptyChoiceID, node_id);
        else
            choice_ids.push_back(choice.id);
        if (choice.text_key.empty()) Diagnose(out, DialogueIssue::EmptyTextKey, node_id, choice.id);
        if (!NodeExists(ids, choice.target)) {
            Diagnose(out, DialogueIssue::MissingTarget, node_id, choice.id, choice.target);
        }
        CheckConditionKeys(out, choice.conditions, node_id, choice.id);
        CheckEffectKeys(out, choice.effects, node_id, choice.id);
    }
    ReportDuplicates(out, choice_ids, DialogueIssue::DuplicateChoiceID, node_id);
}

void ValidateBranchNode(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                        std::string_view node_id, const DialogueBranch& branch) {
    if (branch.edges.empty()) Diagnose(out, DialogueIssue::EmptyBranch, node_id);
    for (const auto& edge : branch.edges) {
        if (!NodeExists(ids, edge.target)) Diagnose(out, DialogueIssue::MissingTarget, node_id, {}, edge.target);
        CheckConditionKeys(out, edge.conditions, node_id, {});
        CheckEffectKeys(out, edge.effects, node_id, {});
    }
}

void ValidateNode(std::vector<DialogueDiagnostic>& out, std::span<const std::string_view> ids,
                  const DialogueNode& node) {
    if (node.id.empty()) Diagnose(out, DialogueIssue::EmptyNodeID);
    if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
        ValidateLineNode(out, ids, node.id, *line);
    } else if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
        ValidateChoiceNode(out, ids, node.id, *choices);
    } else if (const auto* branch = std::get_if<DialogueBranch>(&node.body)) {
        ValidateBranchNode(out, ids, node.id, *branch);
    } else if (const auto* end = std::get_if<DialogueEnd>(&node.body); end && end->ending_key.empty()) {
        Diagnose(out, DialogueIssue::EmptyEndingKey, node.id);
    }
}

} // namespace

std::vector<DialogueDiagnostic> Validate(const DialogueStory& story) {
    std::vector<DialogueDiagnostic> out;
    if (story.id.empty()) Diagnose(out, DialogueIssue::EmptyStoryID);

    std::vector<std::string_view> ids;
    ids.reserve(story.nodes.size());
    for (const auto& node : story.nodes) ids.push_back(node.id);
    ReportDuplicates(out, ids, DialogueIssue::DuplicateNodeID);

    if (story.initial.empty())
        Diagnose(out, DialogueIssue::EmptyInitial);
    else if (!NodeExists(ids, story.initial))
        Diagnose(out, DialogueIssue::MissingInitial, {}, {}, story.initial);

    for (const auto& node : story.nodes) ValidateNode(out, ids, node);
    return out;
}

} // namespace bof3
