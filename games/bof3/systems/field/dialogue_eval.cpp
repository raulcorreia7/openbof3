#include "dialogue_staged.hpp"

#include <algorithm>

namespace bof3 {
namespace {

constexpr u32 kMaxEvalSteps = 4096u;

bool ApplyFlagOp(DialogueFlagOp op, bool current, bool& next) noexcept {
    switch (op) {
    case DialogueFlagOp::Set:
        next = true;
        return true;
    case DialogueFlagOp::Clear:
        next = false;
        return true;
    case DialogueFlagOp::Toggle:
        next = !current;
        return true;
    }
    return false;
}

bool ApplyVariableOp(DialogueVariableOp op, i64 current, i64 operand, i64& next) noexcept {
    switch (op) {
    case DialogueVariableOp::Set:
        next = operand;
        return true;
    case DialogueVariableOp::Add:
        return AddChecked(current, operand, next);
    case DialogueVariableOp::Subtract:
        return SubChecked(current, operand, next);
    }
    return false;
}

template <typename Staged>
bool StageFlagEffect(const DialogueContext& context, const DialogueFlagEffect& effect, Staged& staged) {
    if (effect.key.empty()) return false;
    DialogueWrite* existing = staged.find(DialogueValueKind::Flag, effect.key);
    bool current{};
    if (existing) {
        current = existing->flag;
    } else if (!staged.ReadFlag(context, effect.key, current)) {
        return false;
    }
    bool next{};
    if (!ApplyFlagOp(effect.op, current, next)) return false;
    if (existing) {
        existing->flag = next;
    } else {
        staged.writes.push_back({.key = effect.key, .kind = DialogueValueKind::Flag, .flag = next});
    }
    return true;
}

template <typename Staged>
bool StageVariableEffect(const DialogueContext& context, const DialogueVariableEffect& effect, Staged& staged) {
    if (effect.key.empty()) return false;
    DialogueWrite* existing = staged.find(DialogueValueKind::Variable, effect.key);
    i64 current{};
    if (existing) {
        current = existing->value;
    } else if (!staged.ReadVariable(context, effect.key, current)) {
        return false;
    }
    i64 next{};
    if (!ApplyVariableOp(effect.op, current, effect.value, next)) return false;
    if (existing) {
        existing->value = next;
    } else {
        staged.writes.push_back({.value = next, .key = effect.key, .kind = DialogueValueKind::Variable});
    }
    return true;
}

template <typename Staged>
bool StageChapterEffect(const DialogueContext& context, const DialogueChapterEffect& effect, Staged& staged) {
    i64 current{};
    if (!staged.ReadChapter(context, current)) return false;
    if (DialogueWrite* existing = staged.find(DialogueValueKind::Chapter, {})) {
        existing->value = effect.value;
    } else {
        staged.writes.push_back({.value = effect.value, .key = {}, .kind = DialogueValueKind::Chapter});
    }
    return true;
}

} // namespace

DialogueRunner::Check DialogueRunner::CheckCondition(const DialogueCondition& condition,
                                                     const StagedState& staged) const noexcept {
    const auto to_check = [](DialogueCompare op, i64 lhs, i64 rhs) -> Check {
        bool matched = false;
        if (!CompareDialogueValues(op, lhs, rhs, matched)) return Check::Invalid;
        return matched ? Check::True : Check::False;
    };

    if (const auto* flag = std::get_if<DialogueFlagCondition>(&condition)) {
        if (flag->key.empty()) return Check::Invalid;
        bool value{};
        if (!staged.ReadFlag(m_context, flag->key, value)) return Check::Invalid;
        return value == flag->value ? Check::True : Check::False;
    }
    if (const auto* variable = std::get_if<DialogueVariableCondition>(&condition)) {
        if (variable->key.empty()) return Check::Invalid;
        i64 value{};
        if (!staged.ReadVariable(m_context, variable->key, value)) return Check::Invalid;
        return to_check(variable->compare, value, variable->value);
    }
    if (const auto* chapter = std::get_if<DialogueChapterCondition>(&condition)) {
        i64 value{};
        if (!staged.ReadChapter(m_context, value)) return Check::Invalid;
        return to_check(chapter->compare, value, chapter->value);
    }
    return Check::Invalid;
}

DialogueRunner::Check DialogueRunner::CheckConditions(std::span<const DialogueCondition> conditions,
                                                      const StagedState& staged) const noexcept {
    bool all_true = true;
    for (const auto& condition : conditions) {
        const Check check = CheckCondition(condition, staged);
        if (check == Check::Invalid) return Check::Invalid;
        if (check == Check::False) all_true = false;
    }
    return all_true ? Check::True : Check::False;
}

bool DialogueRunner::StageEffects(std::span<const DialogueEffect> effects, StagedState& staged) const {
    if (effects.empty()) return true;
    if (!m_context.commit_batch) return false;

    for (const auto& effect : effects) {
        if (const auto* flag = std::get_if<DialogueFlagEffect>(&effect)) {
            if (!StageFlagEffect(m_context, *flag, staged)) return false;
        } else if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) {
            if (!StageVariableEffect(m_context, *variable, staged)) return false;
        } else if (const auto* chapter = std::get_if<DialogueChapterEffect>(&effect)) {
            if (!StageChapterEffect(m_context, *chapter, staged)) return false;
        } else {
            return false;
        }
    }
    return true;
}

bool DialogueRunner::CommitStaged(StagedState& staged) const {
    if (staged.writes.empty()) return true;
    if (!m_context.commit_batch) return false;
    return m_context.commit_batch(m_context.user, std::span<const DialogueWrite>(staged.writes));
}

DialogueRunner::SettleResult DialogueRunner::Settle(usize start, StagedState& staged) const {
    if (m_story == nullptr) return {.ok = false, .node = start, .blocked = DialogueBlock::MissingNode};
    const u32 requested_limit = m_context.max_branch_steps == 0u ? kDefaultBranchSteps : m_context.max_branch_steps;
    const u32 limit = std::min(requested_limit, kMaxEvalSteps);
    usize node = start;
    for (u32 steps = 0u; steps <= limit; ++steps) {
        if (node >= m_story->nodes.size()) return {.ok = false, .node = node, .blocked = DialogueBlock::MissingNode};
        const auto& current = m_story->nodes[node];
        if (!std::holds_alternative<DialogueBranch>(current.body)) {
            if (!CommitStaged(staged)) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::CommitFailed};
            }
            return {.ok = true, .node = node, .blocked = DialogueBlock::None};
        }
        if (steps >= limit) return {.ok = false, .node = node, .blocked = DialogueBlock::BranchStepLimit};
        const auto& branch = std::get<DialogueBranch>(current.body);
        bool taken = false;
        for (const auto& edge : branch.edges) {
            const Check check = CheckConditions(edge.conditions, staged);
            if (check == Check::Invalid) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::InvalidCondition};
            }
            if (check == Check::False) continue;
            const usize target = FindNode(edge.target);
            if (target == kNoNode) return {.ok = false, .node = node, .blocked = DialogueBlock::MissingNode};
            if (!StageEffects(edge.effects, staged)) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::InvalidEffect};
            }
            node = target;
            taken = true;
            break;
        }
        if (!taken) return {.ok = false, .node = node, .blocked = DialogueBlock::NoBranch};
    }
    return {.ok = false, .node = node, .blocked = DialogueBlock::BranchStepLimit};
}

} // namespace bof3
