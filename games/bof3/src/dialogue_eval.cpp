#include "dialogue_staged.hpp"

namespace bof3 {
namespace {

bool apply_flag_op(DialogueFlagOp op, bool current, bool& next) noexcept {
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

bool apply_variable_op(DialogueVariableOp op, i64 current, i64 operand, i64& next) noexcept {
    switch (op) {
    case DialogueVariableOp::Set:
        next = operand;
        return true;
    case DialogueVariableOp::Add:
        return add_checked(current, operand, next);
    case DialogueVariableOp::Subtract:
        return sub_checked(current, operand, next);
    }
    return false;
}

template <typename Staged>
bool stage_flag_effect(const DialogueContext& context, const DialogueFlagEffect& effect, Staged& staged) {
    if (effect.key.empty()) return false;
    DialogueWrite* existing = staged.find(DialogueValueKind::Flag, effect.key);
    bool current{};
    if (existing) {
        current = existing->flag;
    } else if (!staged.read_flag(context, effect.key, current)) {
        return false;
    }
    bool next{};
    if (!apply_flag_op(effect.op, current, next)) return false;
    if (existing) {
        existing->flag = next;
    } else {
        staged.writes.push_back({.key = effect.key, .kind = DialogueValueKind::Flag, .flag = next});
    }
    return true;
}

template <typename Staged>
bool stage_variable_effect(const DialogueContext& context, const DialogueVariableEffect& effect, Staged& staged) {
    if (effect.key.empty()) return false;
    DialogueWrite* existing = staged.find(DialogueValueKind::Variable, effect.key);
    i64 current{};
    if (existing) {
        current = existing->value;
    } else if (!staged.read_variable(context, effect.key, current)) {
        return false;
    }
    i64 next{};
    if (!apply_variable_op(effect.op, current, effect.value, next)) return false;
    if (existing) {
        existing->value = next;
    } else {
        staged.writes.push_back({.value = next, .key = effect.key, .kind = DialogueValueKind::Variable});
    }
    return true;
}

template <typename Staged>
bool stage_chapter_effect(const DialogueContext& context, const DialogueChapterEffect& effect, Staged& staged) {
    i64 current{};
    if (!staged.read_chapter(context, current)) return false;
    if (DialogueWrite* existing = staged.find(DialogueValueKind::Chapter, {})) {
        existing->value = effect.value;
    } else {
        staged.writes.push_back({.value = effect.value, .key = {}, .kind = DialogueValueKind::Chapter});
    }
    return true;
}

} // namespace

DialogueRunner::Check DialogueRunner::check_condition(const DialogueCondition& condition,
                                                      const StagedState& staged) const noexcept {
    const auto to_check = [](DialogueCompare op, i64 lhs, i64 rhs) -> Check {
        bool matched = false;
        if (!compare_dialogue_values(op, lhs, rhs, matched)) return Check::Invalid;
        return matched ? Check::True : Check::False;
    };

    if (const auto* flag = std::get_if<DialogueFlagCondition>(&condition)) {
        if (flag->key.empty()) return Check::Invalid;
        bool value{};
        if (!staged.read_flag(context_, flag->key, value)) return Check::Invalid;
        return value == flag->value ? Check::True : Check::False;
    }
    if (const auto* variable = std::get_if<DialogueVariableCondition>(&condition)) {
        if (variable->key.empty()) return Check::Invalid;
        i64 value{};
        if (!staged.read_variable(context_, variable->key, value)) return Check::Invalid;
        return to_check(variable->compare, value, variable->value);
    }
    if (const auto* chapter = std::get_if<DialogueChapterCondition>(&condition)) {
        i64 value{};
        if (!staged.read_chapter(context_, value)) return Check::Invalid;
        return to_check(chapter->compare, value, chapter->value);
    }
    return Check::Invalid;
}

DialogueRunner::Check DialogueRunner::check_conditions(std::span<const DialogueCondition> conditions,
                                                       const StagedState& staged) const noexcept {
    bool all_true = true;
    for (const auto& condition : conditions) {
        const Check check = check_condition(condition, staged);
        if (check == Check::Invalid) return Check::Invalid;
        if (check == Check::False) all_true = false;
    }
    return all_true ? Check::True : Check::False;
}

bool DialogueRunner::stage_effects(std::span<const DialogueEffect> effects, StagedState& staged) const {
    if (effects.empty()) return true;
    if (!context_.commit_batch) return false;

    for (const auto& effect : effects) {
        if (const auto* flag = std::get_if<DialogueFlagEffect>(&effect)) {
            if (!stage_flag_effect(context_, *flag, staged)) return false;
        } else if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) {
            if (!stage_variable_effect(context_, *variable, staged)) return false;
        } else if (const auto* chapter = std::get_if<DialogueChapterEffect>(&effect)) {
            if (!stage_chapter_effect(context_, *chapter, staged)) return false;
        } else {
            return false;
        }
    }
    return true;
}

bool DialogueRunner::commit_staged(StagedState& staged) const {
    if (staged.writes.empty()) return true;
    if (!context_.commit_batch) return false;
    return context_.commit_batch(context_.user, std::span<const DialogueWrite>(staged.writes));
}

DialogueRunner::SettleResult DialogueRunner::settle(usize start, StagedState& staged) const {
    const u32 limit = context_.max_branch_steps == 0 ? kDefaultBranchSteps : context_.max_branch_steps;
    usize node = start;
    u32 steps = 0;
    for (;;) {
        if (node >= story_->nodes.size()) return {.ok = false, .node = node, .blocked = DialogueBlock::MissingNode};
        const auto& current = story_->nodes[node];
        if (!std::holds_alternative<DialogueBranch>(current.body)) {
            if (!commit_staged(staged)) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::CommitFailed};
            }
            return {.ok = true, .node = node, .blocked = DialogueBlock::None};
        }
        if (steps >= limit) return {.ok = false, .node = node, .blocked = DialogueBlock::BranchStepLimit};
        ++steps;
        const auto& branch = std::get<DialogueBranch>(current.body);
        bool taken = false;
        for (const auto& edge : branch.edges) {
            const Check check = check_conditions(edge.conditions, staged);
            if (check == Check::Invalid) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::InvalidCondition};
            }
            if (check == Check::False) continue;
            const usize target = find_node(edge.target);
            if (target == kNoNode) return {.ok = false, .node = node, .blocked = DialogueBlock::MissingNode};
            if (!stage_effects(edge.effects, staged)) {
                return {.ok = false, .node = node, .blocked = DialogueBlock::InvalidEffect};
            }
            node = target;
            taken = true;
            break;
        }
        if (!taken) return {.ok = false, .node = node, .blocked = DialogueBlock::NoBranch};
    }
}

} // namespace bof3
