#include "dialogue_state.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <system_error>
#include <utility>

namespace bof3 {
namespace {

constexpr bool all_digits(std::string_view key) noexcept {
    if (key.empty()) return false;
    return std::ranges::all_of(key, [](char ch) noexcept { return ch >= '0' && ch <= '9'; });
}

template <typename Container> auto lower_bound_by_key(Container& entries, std::string_view key) noexcept {
    return std::lower_bound(entries.begin(), entries.end(), key, [](const auto& entry, std::string_view value) {
        return std::string_view(entry.key) < value;
    });
}

void collect_conditions(std::span<const DialogueCondition> conditions, std::vector<std::string_view>& flags,
                        std::vector<std::string_view>& variables) {
    for (const DialogueCondition& condition : conditions) {
        if (const auto* flag = std::get_if<DialogueFlagCondition>(&condition)) {
            flags.push_back(flag->key);
        } else if (const auto* variable = std::get_if<DialogueVariableCondition>(&condition)) {
            variables.push_back(variable->key);
        }
    }
}

void collect_effects(std::span<const DialogueEffect> effects, std::vector<std::string_view>& flags,
                     std::vector<std::string_view>& variables) {
    for (const DialogueEffect& effect : effects) {
        if (const auto* flag = std::get_if<DialogueFlagEffect>(&effect)) {
            flags.push_back(flag->key);
        } else if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) {
            variables.push_back(variable->key);
        }
    }
}

void normalize_keys(std::vector<std::string_view>& keys) {
    std::ranges::sort(keys);
    const auto unique = std::ranges::unique(keys);
    keys.erase(unique.begin(), unique.end());
}

} // namespace

DialogueState::DialogueState(ScenarioState& scenario, FlagStore& flags, u32 stock_flags) noexcept
    : scenario_(&scenario), flags_(&flags), stock_flags_(stock_flags) {}

void DialogueState::set_text_resolver(DialogueContext::ResolveText resolver, void* user) noexcept {
    text_resolver_ = resolver;
    text_resolver_user_ = user;
}

DialogueContext DialogueState::context(std::string_view locale) noexcept {
    DialogueContext context;
    context.user = this;
    context.read_flag = [](void* user, std::string_view key, bool& out) noexcept {
        return static_cast<DialogueState*>(user)->read_flag(key, out);
    };
    context.read_variable = [](void* user, std::string_view key, i64& out) noexcept {
        return static_cast<DialogueState*>(user)->read_variable(key, out);
    };
    context.read_chapter = [](void* user, i64& out) noexcept {
        return static_cast<DialogueState*>(user)->read_chapter(out);
    };
    context.commit_batch = [](void* user, std::span<const DialogueWrite> writes) noexcept {
        return static_cast<DialogueState*>(user)->commit(writes);
    };
    context.resolve_text = [](void* user, std::string_view key, std::string_view tag) noexcept {
        const auto* self = static_cast<const DialogueState*>(user);
        if (!self->text_resolver_) return std::string_view{};
        return self->text_resolver_(self->text_resolver_user_, key, tag);
    };
    context.locale = locale;
    return context;
}

DialogueState::KeyKind DialogueState::classify_key(std::string_view key, u64& index) noexcept {
    index = 0;
    if (key.empty()) return KeyKind::Invalid;
    if (!all_digits(key)) return KeyKind::Named;
    if (key.size() > 1 && key.front() == '0') return KeyKind::Invalid;

    u64 value = 0;
    const char* const begin = key.data();
    const char* const end = begin + key.size();
    const auto [ptr, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || ptr != end) return KeyKind::Invalid;
    index = value;
    return KeyKind::Stock;
}

bool DialogueState::valid_stock_flag(u64 index) const noexcept {
    return index <= std::numeric_limits<u32>::max() && index < static_cast<u64>(stock_flags_);
}

DialogueState::NamedFlag* DialogueState::find_named_flag(std::string_view key) noexcept {
    const auto it = lower_bound_by_key(named_flags_, key);
    if (it == named_flags_.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

const DialogueState::NamedFlag* DialogueState::find_named_flag(std::string_view key) const noexcept {
    const auto it = lower_bound_by_key(named_flags_, key);
    if (it == named_flags_.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

DialogueState::NamedVariable* DialogueState::find_named_variable(std::string_view key) noexcept {
    const auto it = lower_bound_by_key(named_variables_, key);
    if (it == named_variables_.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

const DialogueState::NamedVariable* DialogueState::find_named_variable(std::string_view key) const noexcept {
    const auto it = lower_bound_by_key(named_variables_, key);
    if (it == named_variables_.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

bool DialogueState::register_flag(std::string_view key) {
    u64 index = 0;
    if (classify_key(key, index) != KeyKind::Named) return false;
    const auto it = lower_bound_by_key(named_flags_, key);
    if (it != named_flags_.end() && std::string_view(it->key) == key) return true;
    named_flags_.insert(it, NamedFlag{std::string(key), false});
    return true;
}

bool DialogueState::register_variable(std::string_view key) {
    u64 index = 0;
    if (classify_key(key, index) != KeyKind::Named) return false;
    const auto it = lower_bound_by_key(named_variables_, key);
    if (it != named_variables_.end() && std::string_view(it->key) == key) return true;
    named_variables_.insert(it, NamedVariable{std::string(key), 0});
    return true;
}

void DialogueState::register_story(const DialogueStory& story) {
    std::vector<std::string_view> flags;
    std::vector<std::string_view> variables;
    for (const DialogueNode& node : story.nodes) {
        if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
            for (const DialogueChoice& choice : choices->choices) {
                collect_conditions(choice.conditions, flags, variables);
                collect_effects(choice.effects, flags, variables);
            }
        } else if (const auto* branch = std::get_if<DialogueBranch>(&node.body)) {
            for (const DialogueBranchEdge& edge : branch->edges) {
                collect_conditions(edge.conditions, flags, variables);
                collect_effects(edge.effects, flags, variables);
            }
        }
    }
    normalize_keys(flags);
    normalize_keys(variables);

    for (const std::string_view key : flags) (void)register_flag(key);
    for (const std::string_view key : variables) (void)register_variable(key);
}

bool DialogueState::read_flag(std::string_view key, bool& out) const noexcept {
    u64 index = 0;
    const KeyKind kind = classify_key(key, index);
    if (kind == KeyKind::Invalid) return false;
    if (kind == KeyKind::Stock) {
        if (!valid_stock_flag(index)) return false;
        out = flags_->test(static_cast<u32>(index));
        return true;
    }
    const NamedFlag* named = find_named_flag(key);
    if (named == nullptr) return false;
    out = named->value;
    return true;
}

bool DialogueState::read_variable(std::string_view key, i64& out) const noexcept {
    u64 index = 0;
    const KeyKind kind = classify_key(key, index);
    if (kind == KeyKind::Invalid) return false;
    if (kind == KeyKind::Stock) {
        if (index >= static_cast<u64>(scenario_->variables.size())) return false;
        out = scenario_->variables[static_cast<usize>(index)];
        return true;
    }
    const NamedVariable* named = find_named_variable(key);
    if (named == nullptr) return false;
    out = named->value;
    return true;
}

bool DialogueState::read_chapter(i64& out) const noexcept {
    out = scenario_->scenario_id;
    return true;
}

bool DialogueState::plan_commit(std::span<const DialogueWrite> writes, usize& flag_words) const noexcept {
    flag_words = flags_->words.size();
    for (const DialogueWrite& write : writes) {
        if (write.kind == DialogueValueKind::Chapter) {
            if (!std::in_range<i32>(write.value)) return false;
            continue;
        }
        if (write.kind == DialogueValueKind::Variable) {
            u64 index = 0;
            const KeyKind kind = classify_key(write.key, index);
            if (kind == KeyKind::Invalid) return false;
            if (kind == KeyKind::Named) {
                if (find_named_variable(write.key) == nullptr) return false;
                continue;
            }
            if (index >= static_cast<u64>(scenario_->variables.size())) return false;
            if (!std::in_range<i32>(write.value)) return false;
            continue;
        }
        if (write.kind == DialogueValueKind::Flag) {
            u64 index = 0;
            const KeyKind kind = classify_key(write.key, index);
            if (kind == KeyKind::Invalid) return false;
            if (kind == KeyKind::Named) {
                if (find_named_flag(write.key) == nullptr) return false;
                continue;
            }
            if (!valid_stock_flag(index)) return false;
            if (write.flag) {
                const u32 bit = static_cast<u32>(index);
                flag_words = std::max(flag_words, static_cast<usize>(bit >> 6u) + 1);
            }
            continue;
        }
        return false;
    }
    return true;
}

void DialogueState::apply_commit(std::span<const DialogueWrite> writes) noexcept {
    for (const DialogueWrite& write : writes) {
        if (write.kind == DialogueValueKind::Chapter) {
            scenario_->scenario_id = static_cast<i32>(write.value);
            continue;
        }
        u64 index = 0;
        if (write.kind == DialogueValueKind::Variable) {
            if (classify_key(write.key, index) == KeyKind::Stock) {
                scenario_->variables[static_cast<usize>(index)] = static_cast<i32>(write.value);
            } else if (NamedVariable* named = find_named_variable(write.key)) {
                named->value = write.value;
            }
            continue;
        }
        if (write.kind == DialogueValueKind::Flag) {
            if (classify_key(write.key, index) == KeyKind::Stock) {
                flags_->set_value(static_cast<u32>(index), write.flag);
            } else if (NamedFlag* named = find_named_flag(write.key)) {
                named->value = write.flag;
            }
        }
    }
}

bool DialogueState::commit(std::span<const DialogueWrite> writes) noexcept {
    if (writes.empty()) return true;
    try {
        usize flag_words = 0;
        if (!plan_commit(writes, flag_words)) return false;
        if (flag_words > flags_->words.size()) {
            flags_->words.reserve(flag_words);
            flags_->words.resize(flag_words, u64{0});
        }
        apply_commit(writes);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace bof3
