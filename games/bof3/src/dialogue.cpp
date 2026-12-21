#include <bof3/dialogue.hpp>

#include <algorithm>
#include <limits>

namespace bof3 {

namespace {

constexpr u32 kDefaultBranchSteps = 1024;

DialogueNodeKind kind_of(const DialogueNode& node) noexcept {
    if (std::holds_alternative<DialogueLine>(node.body)) return DialogueNodeKind::Line;
    if (std::holds_alternative<DialogueChoiceNode>(node.body)) return DialogueNodeKind::Choice;
    if (std::holds_alternative<DialogueBranch>(node.body)) return DialogueNodeKind::Branch;
    if (std::holds_alternative<DialogueEnd>(node.body)) return DialogueNodeKind::End;
    return DialogueNodeKind::None;
}

constexpr bool add_checked(i64 a, i64 b, i64& out) noexcept {
    constexpr i64 max = std::numeric_limits<i64>::max();
    constexpr i64 min = std::numeric_limits<i64>::min();
    if (b > 0 && a > max - b) return false;
    if (b < 0 && a < min - b) return false;
    out = a + b;
    return true;
}

constexpr bool sub_checked(i64 a, i64 b, i64& out) noexcept {
    constexpr i64 max = std::numeric_limits<i64>::max();
    constexpr i64 min = std::numeric_limits<i64>::min();
    if (b > 0 && a < min + b) return false;
    if (b < 0 && a > max + b) return false;
    out = a - b;
    return true;
}

void diagnose(std::vector<DialogueDiagnostic>& out, DialogueIssue issue, std::string_view node = {},
              std::string_view choice = {}, std::string_view target = {}) {
    out.push_back(
        {.issue = issue, .node = std::string(node), .choice = std::string(choice), .target = std::string(target)});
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

} // namespace

std::vector<DialogueDiagnostic> validate(const DialogueStory& story) {
    std::vector<DialogueDiagnostic> out;
    if (story.id.empty()) diagnose(out, DialogueIssue::EmptyStoryId);

    std::vector<std::string_view> ids;
    ids.reserve(story.nodes.size());
    for (const auto& node : story.nodes) ids.push_back(node.id);
    std::ranges::sort(ids);
    for (usize i = 1; i < ids.size(); ++i) {
        if (!ids[i].empty() && ids[i] == ids[i - 1]) diagnose(out, DialogueIssue::DuplicateNodeId, ids[i]);
    }

    const auto exists = [&](const std::string& id) {
        return !id.empty() && std::ranges::binary_search(ids, std::string_view(id));
    };
    if (story.initial.empty())
        diagnose(out, DialogueIssue::EmptyInitial);
    else if (!exists(story.initial))
        diagnose(out, DialogueIssue::MissingInitial, {}, {}, story.initial);

    for (const auto& node : story.nodes) {
        if (node.id.empty()) diagnose(out, DialogueIssue::EmptyNodeId);
        if (const auto* line = std::get_if<DialogueLine>(&node.body)) {
            if (line->text_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node.id);
            if (!exists(line->target)) diagnose(out, DialogueIssue::MissingTarget, node.id, {}, line->target);
            continue;
        }
        if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
            if (choices->prompt_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node.id);
            if (choices->choices.empty()) diagnose(out, DialogueIssue::EmptyChoiceList, node.id);
            std::vector<std::string_view> choice_ids;
            choice_ids.reserve(choices->choices.size());
            for (const auto& choice : choices->choices) {
                if (choice.id.empty())
                    diagnose(out, DialogueIssue::EmptyChoiceId, node.id);
                else
                    choice_ids.push_back(choice.id);
                if (choice.text_key.empty()) diagnose(out, DialogueIssue::EmptyTextKey, node.id, choice.id);
                if (!exists(choice.target)) {
                    diagnose(out, DialogueIssue::MissingTarget, node.id, choice.id, choice.target);
                }
                check_condition_keys(out, choice.conditions, node.id, choice.id);
                check_effect_keys(out, choice.effects, node.id, choice.id);
            }
            std::ranges::sort(choice_ids);
            for (usize i = 1; i < choice_ids.size(); ++i) {
                if (choice_ids[i] == choice_ids[i - 1]) {
                    diagnose(out, DialogueIssue::DuplicateChoiceId, node.id, choice_ids[i]);
                }
            }
            continue;
        }
        if (const auto* branch = std::get_if<DialogueBranch>(&node.body)) {
            if (branch->edges.empty()) diagnose(out, DialogueIssue::EmptyBranch, node.id);
            for (const auto& edge : branch->edges) {
                if (!exists(edge.target)) diagnose(out, DialogueIssue::MissingTarget, node.id, {}, edge.target);
                check_condition_keys(out, edge.conditions, node.id, {});
                check_effect_keys(out, edge.effects, node.id, {});
            }
            continue;
        }
        if (const auto* end = std::get_if<DialogueEnd>(&node.body); end && end->ending_key.empty()) {
            diagnose(out, DialogueIssue::EmptyEndingKey, node.id);
        }
    }
    return out;
}

struct DialogueRunner::StagedState {
    std::vector<DialogueWrite> writes;

    [[nodiscard]] DialogueWrite* find(DialogueValueKind kind, std::string_view key) noexcept {
        for (auto& write : writes) {
            if (write.kind == kind && write.key == key) return &write;
        }
        return nullptr;
    }

    [[nodiscard]] const DialogueWrite* find(DialogueValueKind kind, std::string_view key) const noexcept {
        for (const auto& write : writes) {
            if (write.kind == kind && write.key == key) return &write;
        }
        return nullptr;
    }

    [[nodiscard]] bool read_flag(const DialogueContext& context, std::string_view key, bool& out) const noexcept {
        if (const auto* write = find(DialogueValueKind::Flag, key)) {
            out = write->flag;
            return true;
        }
        return context.read_flag && context.read_flag(context.user, key, out);
    }

    [[nodiscard]] bool read_variable(const DialogueContext& context, std::string_view key, i64& out) const noexcept {
        if (const auto* write = find(DialogueValueKind::Variable, key)) {
            out = write->value;
            return true;
        }
        return context.read_variable && context.read_variable(context.user, key, out);
    }

    [[nodiscard]] bool read_chapter(const DialogueContext& context, i64& out) const noexcept {
        if (const auto* write = find(DialogueValueKind::Chapter, {})) {
            out = write->value;
            return true;
        }
        return context.read_chapter && context.read_chapter(context.user, out);
    }
};

struct DialogueRunner::SettleResult {
    bool ok{};
    usize node{};
    DialogueBlock blocked{DialogueBlock::None};
};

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

DialogueRunner::Check DialogueRunner::check_condition(const DialogueCondition& condition,
                                                      const StagedState& staged) const noexcept {
    const auto compare = [](DialogueCompare op, i64 lhs, i64 rhs) -> Check {
        switch (op) {
        case DialogueCompare::Equal:
            return lhs == rhs ? Check::True : Check::False;
        case DialogueCompare::NotEqual:
            return lhs != rhs ? Check::True : Check::False;
        case DialogueCompare::Less:
            return lhs < rhs ? Check::True : Check::False;
        case DialogueCompare::LessEqual:
            return lhs <= rhs ? Check::True : Check::False;
        case DialogueCompare::Greater:
            return lhs > rhs ? Check::True : Check::False;
        case DialogueCompare::GreaterEqual:
            return lhs >= rhs ? Check::True : Check::False;
        }
        return Check::Invalid;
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
        return compare(variable->compare, value, variable->value);
    }
    if (const auto* chapter = std::get_if<DialogueChapterCondition>(&condition)) {
        i64 value{};
        if (!staged.read_chapter(context_, value)) return Check::Invalid;
        return compare(chapter->compare, value, chapter->value);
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
            if (flag->key.empty()) return false;
            DialogueWrite* existing = staged.find(DialogueValueKind::Flag, flag->key);
            bool current{};
            if (existing) {
                current = existing->flag;
            } else if (!staged.read_flag(context_, flag->key, current)) {
                return false;
            }
            bool next{};
            switch (flag->op) {
            case DialogueFlagOp::Set:
                next = true;
                break;
            case DialogueFlagOp::Clear:
                next = false;
                break;
            case DialogueFlagOp::Toggle:
                next = !current;
                break;
            default:
                return false;
            }
            if (existing) {
                existing->flag = next;
            } else {
                staged.writes.push_back({.key = flag->key, .kind = DialogueValueKind::Flag, .flag = next});
            }
            continue;
        }
        if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) {
            if (variable->key.empty()) return false;
            DialogueWrite* existing = staged.find(DialogueValueKind::Variable, variable->key);
            i64 current{};
            if (existing) {
                current = existing->value;
            } else if (!staged.read_variable(context_, variable->key, current)) {
                return false;
            }
            i64 next{};
            switch (variable->op) {
            case DialogueVariableOp::Set:
                next = variable->value;
                break;
            case DialogueVariableOp::Add:
                if (!add_checked(current, variable->value, next)) return false;
                break;
            case DialogueVariableOp::Subtract:
                if (!sub_checked(current, variable->value, next)) return false;
                break;
            default:
                return false;
            }
            if (existing) {
                existing->value = next;
            } else {
                staged.writes.push_back({.value = next, .key = variable->key, .kind = DialogueValueKind::Variable});
            }
            continue;
        }
        if (const auto* chapter = std::get_if<DialogueChapterEffect>(&effect)) {
            i64 current{};
            if (!staged.read_chapter(context_, current)) return false;
            if (DialogueWrite* existing = staged.find(DialogueValueKind::Chapter, {})) {
                existing->value = chapter->value;
            } else {
                staged.writes.push_back({.value = chapter->value, .key = {}, .kind = DialogueValueKind::Chapter});
            }
            continue;
        }
        return false;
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
    if (cursor.story != story_->id || cursor.status == DialogueStatus::Empty) return false;
    usize node = kNoNode;
    if (!cursor.node.empty()) {
        node = find_node(cursor.node);
        if (node == kNoNode) return false;
    }
    switch (cursor.status) {
    case DialogueStatus::Active: {
        if (cursor.blocked != DialogueBlock::None || node == kNoNode) return false;
        const auto& body = story_->nodes[node].body;
        if (!std::holds_alternative<DialogueLine>(body) && !std::holds_alternative<DialogueChoiceNode>(body)) {
            return false;
        }
        break;
    }
    case DialogueStatus::Ended: {
        if (cursor.blocked != DialogueBlock::None || node == kNoNode) return false;
        if (!std::holds_alternative<DialogueEnd>(story_->nodes[node].body)) return false;
        break;
    }
    case DialogueStatus::Blocked: {
        if (cursor.blocked == DialogueBlock::None || cursor.blocked == DialogueBlock::MalformedStory ||
            node == kNoNode) {
            return false;
        }
        break;
    }
    default:
        return false;
    }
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
