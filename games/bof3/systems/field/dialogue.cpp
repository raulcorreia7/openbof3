#include "dialogue_staged.hpp"

#include <algorithm>

namespace bof3 {
namespace {

DialogueNodeKind KindOf(const DialogueNode& node) noexcept {
    if (std::holds_alternative<DialogueLine>(node.body)) return DialogueNodeKind::Line;
    if (std::holds_alternative<DialogueChoiceNode>(node.body)) return DialogueNodeKind::Choice;
    if (std::holds_alternative<DialogueBranch>(node.body)) return DialogueNodeKind::Branch;
    if (std::holds_alternative<DialogueEnd>(node.body)) return DialogueNodeKind::End;
    return DialogueNodeKind::None;
}

bool ValidCursorNode(const DialogueCursor& cursor, const DialogueNode& node) noexcept {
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
    : m_story(&story), m_context(context), m_locale(context.locale) {
    m_context.locale = {};
    m_node_order.reserve(story.nodes.size());
    for (usize i = 0; i < story.nodes.size(); ++i) m_node_order.push_back({story.nodes[i].id, i});
    std::ranges::sort(m_node_order, [](const NodeRef& a, const NodeRef& b) {
        if (a.id != b.id) return a.id < b.id;
        return a.index < b.index;
    });
    m_diagnostics = Validate(story);
    m_frame.status = m_status;
    m_frame.blocked = m_blocked;
    m_frame.kind = DialogueNodeKind::None;
}

usize DialogueRunner::FindNode(std::string_view id) const noexcept {
    if (id.empty()) return kNoNode;
    const auto it =
        std::ranges::lower_bound(m_node_order, id, std::ranges::less{}, [](const NodeRef& ref) { return ref.id; });
    if (it == m_node_order.end() || it->id != id) return kNoNode;
    return it->index;
}

bool DialogueRunner::ApplySettle(usize start, StagedState& staged) {
    const SettleResult settled = Settle(start, staged);
    if (!settled.ok) return Block(settled.blocked, settled.node, settled.node != kNoNode);
    m_current = settled.node;
    m_status = std::holds_alternative<DialogueEnd>(m_story->nodes[m_current].body) ? DialogueStatus::Ended
                                                                                   : DialogueStatus::Active;
    m_blocked = DialogueBlock::None;
    RebuildFrame();
    return true;
}

bool DialogueRunner::Block(DialogueBlock reason, usize node, bool has_node) {
    m_blocked = reason;
    m_status = DialogueStatus::Blocked;
    m_current = has_node ? node : kNoNode;
    RebuildFrame();
    return false;
}

void DialogueRunner::ResolveText(std::string_view key, std::string_view& text, bool& resolved) const noexcept {
    resolved = false;
    text = key;
    if (key.empty() || !m_context.resolve_text) return;
    const std::string_view value = m_context.resolve_text(m_context.user, key, m_locale);
    if (value.empty()) return;
    text = value;
    resolved = true;
}

void DialogueRunner::RebuildFrame() {
    m_frame = {};
    m_choices.clear();
    m_frame.status = m_status;
    m_frame.blocked = m_blocked;
    if (!m_story || m_current == kNoNode || m_current >= m_story->nodes.size()) {
        m_frame.kind = DialogueNodeKind::None;
        return;
    }

    const auto& node = m_story->nodes[m_current];
    m_frame.node_id = node.id;
    m_frame.kind = KindOf(node);
    if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
        m_frame.text_key = line->text_key;
        m_frame.speaker_key = line->speaker_key;
        ResolveText(line->text_key, m_frame.text, m_frame.text_resolved);
        ResolveText(line->speaker_key, m_frame.speaker, m_frame.speaker_resolved);
    } else if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
        m_frame.text_key = choices->prompt_key;
        ResolveText(choices->prompt_key, m_frame.text, m_frame.text_resolved);
        StagedState empty;
        m_choices.reserve(choices->choices.size());
        for (const auto& choice : choices->choices) {
            DialogueChoiceView view;
            view.id = choice.id;
            view.text_key = choice.text_key;
            ResolveText(choice.text_key, view.text, view.resolved);
            switch (CheckConditions(choice.conditions, empty)) {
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
            m_choices.push_back(view);
        }
    } else if (const auto* end = std::get_if<DialogueEnd>(&node.body)) {
        m_frame.ending_key = end->ending_key;
        m_frame.text_key = end->ending_key;
        ResolveText(end->ending_key, m_frame.text, m_frame.text_resolved);
    }
    m_frame.choices = m_choices;
}

bool DialogueRunner::Start() {
    m_choices.clear();
    m_current = kNoNode;
    if (!Valid()) return Block(DialogueBlock::MalformedStory, kNoNode, false);
    const usize initial = FindNode(m_story->initial);
    if (initial == kNoNode) return Block(DialogueBlock::MissingNode, kNoNode, false);
    StagedState staged;
    return ApplySettle(initial, staged);
}

bool DialogueRunner::Advance() {
    if (m_status != DialogueStatus::Active || m_current == kNoNode) return false;
    const auto* line = std::get_if<DialogueLine>(&m_story->nodes[m_current].body);
    if (!line) return false;
    const usize target = FindNode(line->target);
    if (target == kNoNode) return Block(DialogueBlock::MissingNode, m_current, true);
    StagedState staged;
    return ApplySettle(target, staged);
}

bool DialogueRunner::Choose(std::string_view choice_id) {
    if (m_status != DialogueStatus::Active || m_current == kNoNode) return false;
    const auto* choices = std::get_if<DialogueChoiceNode>(&m_story->nodes[m_current].body);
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
    const Check check = CheckConditions(chosen->conditions, staged);
    if (check == Check::Invalid) return Block(DialogueBlock::InvalidCondition, m_current, true);
    if (check == Check::False) return false;
    const usize target = FindNode(chosen->target);
    if (target == kNoNode) return Block(DialogueBlock::MissingNode, m_current, true);
    if (!StageEffects(chosen->effects, staged)) return Block(DialogueBlock::InvalidEffect, m_current, true);
    return ApplySettle(target, staged);
}

bool DialogueRunner::Resume(const DialogueCursor& cursor) {
    if (!Valid()) return Block(DialogueBlock::MalformedStory, kNoNode, false);
    if (cursor.story != m_story->id || cursor.status == DialogueStatus::Empty || cursor.node.empty()) return false;
    const usize node = FindNode(cursor.node);
    if (node == kNoNode || !ValidCursorNode(cursor, m_story->nodes[node])) return false;
    m_status = cursor.status;
    m_blocked = cursor.blocked;
    m_current = node;
    RebuildFrame();
    return true;
}

bool DialogueRunner::Refresh() {
    if ((m_status != DialogueStatus::Active && m_status != DialogueStatus::Ended &&
         m_status != DialogueStatus::Blocked) ||
        m_current == kNoNode) {
        return false;
    }
    RebuildFrame();
    return true;
}

DialogueCursor DialogueRunner::Cursor() const {
    DialogueCursor out;
    out.story = m_story ? m_story->id : std::string{};
    if (m_story && m_current != kNoNode && m_current < m_story->nodes.size()) out.node = m_story->nodes[m_current].id;
    out.status = m_status;
    out.blocked = m_blocked;
    return out;
}

} // namespace bof3
