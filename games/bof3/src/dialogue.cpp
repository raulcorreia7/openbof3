#include "dialogue_staged.hpp"

#include <algorithm>

namespace bof3 {
namespace {

DialogueNodeKind kind_of(const DialogueNode& node) noexcept {
    if (std::holds_alternative<DialogueLine>(node.body)) return DialogueNodeKind::Line;
    if (std::holds_alternative<DialogueChoiceNode>(node.body)) return DialogueNodeKind::Choice;
    if (std::holds_alternative<DialogueBranch>(node.body)) return DialogueNodeKind::Branch;
    if (std::holds_alternative<DialogueEnd>(node.body)) return DialogueNodeKind::End;
    return DialogueNodeKind::None;
}

bool valid_cursor_node(const DialogueCursor& cursor, const DialogueNode& node) noexcept {
    switch (cursor.status) {
    case DialogueStatus::Active:
        return cursor.blocked == DialogueBlock::None && (std::holds_alternative<DialogueLine>(node.body) ||
                                                         std::holds_alternative<DialogueChoiceNode>(node.body));
    case DialogueStatus::Ended:
        return cursor.blocked == DialogueBlock::None && std::holds_alternative<DialogueEnd>(node.body);
    case DialogueStatus::Blocked:
        return cursor.blocked != DialogueBlock::None && cursor.blocked != DialogueBlock::MalformedStory;
    default:
        return false;
    }
}

} // namespace

DialogueRunner::DialogueRunner(const DialogueStory& story, DialogueContext context)
    : story_(&story), context_(context), locale_(context.locale) {
    context_.locale = {};
    node_order_.reserve(story.nodes.size());
    for (usize i = 0; i < story.nodes.size(); ++i) node_order_.push_back({story.nodes[i].id, i});
    std::ranges::sort(node_order_, [](const NodeRef& a, const NodeRef& b) {
        if (a.id != b.id) return a.id < b.id;
        return a.index < b.index;
    });
    diagnostics_ = validate(story);
    frame_.status = status_;
    frame_.blocked = blocked_;
    frame_.kind = DialogueNodeKind::None;
}

usize DialogueRunner::find_node(std::string_view id) const noexcept {
    if (id.empty()) return kNoNode;
    const auto it =
        std::ranges::lower_bound(node_order_, id, std::ranges::less{}, [](const NodeRef& ref) { return ref.id; });
    if (it == node_order_.end() || it->id != id) return kNoNode;
    return it->index;
}

bool DialogueRunner::apply_settle(usize start, StagedState& staged) {
    const SettleResult settled = settle(start, staged);
    if (!settled.ok) return block(settled.blocked, settled.node, settled.node != kNoNode);
    current_ = settled.node;
    status_ = std::holds_alternative<DialogueEnd>(story_->nodes[current_].body) ? DialogueStatus::Ended
                                                                                : DialogueStatus::Active;
    blocked_ = DialogueBlock::None;
    rebuild_frame();
    return true;
}

bool DialogueRunner::block(DialogueBlock reason, usize node, bool has_node) {
    blocked_ = reason;
    status_ = DialogueStatus::Blocked;
    current_ = has_node ? node : kNoNode;
    rebuild_frame();
    return false;
}

void DialogueRunner::resolve_text(std::string_view key, std::string_view& text, bool& resolved) const noexcept {
    resolved = false;
    text = key;
    if (key.empty() || !context_.resolve_text) return;
    const std::string_view value = context_.resolve_text(context_.user, key, locale_);
    if (value.empty()) return;
    text = value;
    resolved = true;
}

void DialogueRunner::rebuild_frame() {
    frame_ = {};
    choices_.clear();
    frame_.status = status_;
    frame_.blocked = blocked_;
    if (!story_ || current_ == kNoNode || current_ >= story_->nodes.size()) {
        frame_.kind = DialogueNodeKind::None;
        return;
    }

    const auto& node = story_->nodes[current_];
    frame_.node_id = node.id;
    frame_.kind = kind_of(node);
    if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
        frame_.text_key = line->text_key;
        frame_.speaker_key = line->speaker_key;
        resolve_text(line->text_key, frame_.text, frame_.text_resolved);
        resolve_text(line->speaker_key, frame_.speaker, frame_.speaker_resolved);
    } else if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
        frame_.text_key = choices->prompt_key;
        resolve_text(choices->prompt_key, frame_.text, frame_.text_resolved);
        StagedState empty;
        choices_.reserve(choices->choices.size());
        for (const auto& choice : choices->choices) {
            DialogueChoiceView view;
            view.id = choice.id;
            view.text_key = choice.text_key;
            resolve_text(choice.text_key, view.text, view.resolved);
            switch (check_conditions(choice.conditions, empty)) {
            case Check::True:
                view.state = DialogueChoiceState::Available;
                break;
            case Check::False:
                view.state = DialogueChoiceState::Unavailable;
                break;
            case Check::Invalid:
                view.state = DialogueChoiceState::Invalid;
                break;
            }
            choices_.push_back(view);
        }
    } else if (const auto* end = std::get_if<DialogueEnd>(&node.body)) {
        frame_.ending_key = end->ending_key;
        frame_.text_key = end->ending_key;
        resolve_text(end->ending_key, frame_.text, frame_.text_resolved);
    }
    frame_.choices = choices_;
}

bool DialogueRunner::start() {
    choices_.clear();
    current_ = kNoNode;
    if (!valid()) return block(DialogueBlock::MalformedStory, kNoNode, false);
    const usize initial = find_node(story_->initial);
    if (initial == kNoNode) return block(DialogueBlock::MissingNode, kNoNode, false);
    StagedState staged;
    return apply_settle(initial, staged);
}

bool DialogueRunner::advance() {
    if (status_ != DialogueStatus::Active || current_ == kNoNode) return false;
    const auto* line = std::get_if<DialogueLine>(&story_->nodes[current_].body);
    if (!line) return false;
    const usize target = find_node(line->target);
    if (target == kNoNode) return block(DialogueBlock::MissingNode, current_, true);
    StagedState staged;
    return apply_settle(target, staged);
}

bool DialogueRunner::choose(std::string_view choice_id) {
    if (status_ != DialogueStatus::Active || current_ == kNoNode) return false;
    const auto* choices = std::get_if<DialogueChoiceNode>(&story_->nodes[current_].body);
    if (!choices) return false;
    const DialogueChoice* chosen = nullptr;
    for (const auto& choice : choices->choices) {
        if (choice.id == choice_id) {
            chosen = &choice;
            break;
        }
    }
    if (!chosen) return false;

    StagedState staged;
    const Check check = check_conditions(chosen->conditions, staged);
    if (check == Check::Invalid) return block(DialogueBlock::InvalidCondition, current_, true);
    if (check == Check::False) return false;
    const usize target = find_node(chosen->target);
    if (target == kNoNode) return block(DialogueBlock::MissingNode, current_, true);
    if (!stage_effects(chosen->effects, staged)) return block(DialogueBlock::InvalidEffect, current_, true);
    return apply_settle(target, staged);
}

bool DialogueRunner::resume(const DialogueCursor& cursor) {
    if (!valid()) return block(DialogueBlock::MalformedStory, kNoNode, false);
    if (cursor.story != story_->id || cursor.status == DialogueStatus::Empty || cursor.node.empty()) return false;
    const usize node = find_node(cursor.node);
    if (node == kNoNode || !valid_cursor_node(cursor, story_->nodes[node])) return false;
    status_ = cursor.status;
    blocked_ = cursor.blocked;
    current_ = node;
    rebuild_frame();
    return true;
}

bool DialogueRunner::refresh() {
    if ((status_ != DialogueStatus::Active && status_ != DialogueStatus::Ended && status_ != DialogueStatus::Blocked) ||
        current_ == kNoNode) {
        return false;
    }
    rebuild_frame();
    return true;
}

DialogueCursor DialogueRunner::cursor() const {
    DialogueCursor out;
    out.story = story_ ? story_->id : std::string{};
    if (story_ && current_ != kNoNode && current_ < story_->nodes.size()) out.node = story_->nodes[current_].id;
    out.status = status_;
    out.blocked = blocked_;
    return out;
}

} // namespace bof3
