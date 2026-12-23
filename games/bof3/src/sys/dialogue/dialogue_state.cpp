#include "dialogue_state.hpp"

#include <algorithm>
#include <charconv>
#include <limits>
#include <system_error>
#include <utility>

namespace bof3 {
namespace {

constexpr bool AllDigits(std::string_view key) noexcept {
    if (key.empty()) return false;
    return std::ranges::all_of(key, [](char ch) noexcept { return ch >= '0' && ch <= '9'; });
}

template <typename Container> auto LowerBoundByKey(Container& entries, std::string_view key) noexcept {
    return std::lower_bound(entries.begin(), entries.end(), key, [](const auto& entry, std::string_view value) {
        return std::string_view(entry.key) < value;
    });
}

void CollectConditions(std::span<const DialogueCondition> conditions, std::vector<std::string_view>& flags,
                       std::vector<std::string_view>& variables) {
    for (const DialogueCondition& condition : conditions) {
        if (const auto* flag = std::get_if<DialogueFlagCondition>(&condition)) {
            flags.push_back(flag->key);
        } else if (const auto* variable = std::get_if<DialogueVariableCondition>(&condition)) {
            variables.push_back(variable->key);
        }
    }
}

void CollectEffects(std::span<const DialogueEffect> effects, std::vector<std::string_view>& flags,
                    std::vector<std::string_view>& variables) {
    for (const DialogueEffect& effect : effects) {
        if (const auto* flag = std::get_if<DialogueFlagEffect>(&effect)) {
            flags.push_back(flag->key);
        } else if (const auto* variable = std::get_if<DialogueVariableEffect>(&effect)) {
            variables.push_back(variable->key);
        }
    }
}

void NormalizeKeys(std::vector<std::string_view>& keys) {
    std::ranges::sort(keys);
    const auto unique = std::ranges::unique(keys);
    keys.erase(unique.begin(), unique.end());
}

} // namespace

DialogueState::DialogueState(ScenarioState& scenario, FlagStore& flags, u32 stock_flags) noexcept
    : m_scenario(&scenario), m_flags(&flags), m_stock_flags(stock_flags) {}

void DialogueState::SetTextResolver(DialogueContext::ResolveText resolver, void* user) noexcept {
    m_text_resolver = resolver;
    m_text_resolver_user = user;
}

DialogueContext DialogueState::Context(std::string_view locale) noexcept {
    DialogueContext context;
    context.user = this;
    context.read_flag = [](void* user, std::string_view key, bool& out) noexcept {
        return static_cast<DialogueState*>(user)->ReadFlag(key, out);
    };
    context.read_variable = [](void* user, std::string_view key, i64& out) noexcept {
        return static_cast<DialogueState*>(user)->ReadVariable(key, out);
    };
    context.read_chapter = [](void* user, i64& out) noexcept {
        return static_cast<DialogueState*>(user)->ReadChapter(out);
    };
    context.commit_batch = [](void* user, std::span<const DialogueWrite> writes) noexcept {
        return static_cast<DialogueState*>(user)->Commit(writes);
    };
    context.resolve_text = [](void* user, std::string_view key, std::string_view tag) noexcept {
        const auto* self = static_cast<const DialogueState*>(user);
        if (!self->m_text_resolver) return std::string_view{};
        return self->m_text_resolver(self->m_text_resolver_user, key, tag);
    };
    context.locale = locale;
    return context;
}

DialogueState::KeyKind DialogueState::ClassifyKey(std::string_view key, u64& index) noexcept {
    index = 0;
    if (key.empty()) return KeyKind::Invalid;
    if (!AllDigits(key)) return KeyKind::Named;
    if (key.size() > 1 && key.front() == '0') return KeyKind::Invalid;

    u64 value = 0;
    const char* const begin = key.data();
    const char* const end = begin + key.size();
    const auto [ptr, error] = std::from_chars(begin, end, value);
    if (error != std::errc{} || ptr != end) return KeyKind::Invalid;
    index = value;
    return KeyKind::Stock;
}

bool DialogueState::ValidStockFlag(u64 index) const noexcept {
    return index <= std::numeric_limits<u32>::max() && index < static_cast<u64>(m_stock_flags);
}

DialogueState::NamedFlag* DialogueState::FindNamedFlag(std::string_view key) noexcept {
    const auto it = LowerBoundByKey(m_named_flags, key);
    if (it == m_named_flags.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

const DialogueState::NamedFlag* DialogueState::FindNamedFlag(std::string_view key) const noexcept {
    const auto it = LowerBoundByKey(m_named_flags, key);
    if (it == m_named_flags.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

DialogueState::NamedVariable* DialogueState::FindNamedVariable(std::string_view key) noexcept {
    const auto it = LowerBoundByKey(m_named_variables, key);
    if (it == m_named_variables.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

const DialogueState::NamedVariable* DialogueState::FindNamedVariable(std::string_view key) const noexcept {
    const auto it = LowerBoundByKey(m_named_variables, key);
    if (it == m_named_variables.end() || std::string_view(it->key) != key) return nullptr;
    return &*it;
}

bool DialogueState::RegisterFlag(std::string_view key) {
    u64 index = 0;
    if (ClassifyKey(key, index) != KeyKind::Named) return false;
    const auto it = LowerBoundByKey(m_named_flags, key);
    if (it != m_named_flags.end() && std::string_view(it->key) == key) return true;
    m_named_flags.insert(it, NamedFlag{std::string(key), false});
    return true;
}

bool DialogueState::RegisterVariable(std::string_view key) {
    u64 index = 0;
    if (ClassifyKey(key, index) != KeyKind::Named) return false;
    const auto it = LowerBoundByKey(m_named_variables, key);
    if (it != m_named_variables.end() && std::string_view(it->key) == key) return true;
    m_named_variables.insert(it, NamedVariable{std::string(key), 0});
    return true;
}

void DialogueState::RegisterStory(const DialogueStory& story) {
    std::vector<std::string_view> flags;
    std::vector<std::string_view> variables;
    for (const DialogueNode& node : story.nodes) {
        if (const auto* choices = std::get_if<DialogueChoiceNode>(&node.body)) {
            for (const DialogueChoice& choice : choices->choices) {
                CollectConditions(choice.conditions, flags, variables);
                CollectEffects(choice.effects, flags, variables);
            }
        } else if (const auto* branch = std::get_if<DialogueBranch>(&node.body)) {
            for (const DialogueBranchEdge& edge : branch->edges) {
                CollectConditions(edge.conditions, flags, variables);
                CollectEffects(edge.effects, flags, variables);
            }
        }
    }
    NormalizeKeys(flags);
    NormalizeKeys(variables);

    for (const std::string_view key : flags) (void)RegisterFlag(key);
    for (const std::string_view key : variables) (void)RegisterVariable(key);
}

bool DialogueState::ReadFlag(std::string_view key, bool& out) const noexcept {
    u64 index = 0;
    const KeyKind kind = ClassifyKey(key, index);
    if (kind == KeyKind::Invalid) return false;
    if (kind == KeyKind::Stock) {
        if (!ValidStockFlag(index)) return false;
        out = m_flags->Test(static_cast<u32>(index));
        return true;
    }
    const NamedFlag* named = FindNamedFlag(key);
    if (named == nullptr) return false;
    out = named->value;
    return true;
}

bool DialogueState::ReadVariable(std::string_view key, i64& out) const noexcept {
    u64 index = 0;
    const KeyKind kind = ClassifyKey(key, index);
    if (kind == KeyKind::Invalid) return false;
    if (kind == KeyKind::Stock) {
        if (index >= static_cast<u64>(m_scenario->variables.size())) return false;
        out = m_scenario->variables[static_cast<usize>(index)];
        return true;
    }
    const NamedVariable* named = FindNamedVariable(key);
    if (named == nullptr) return false;
    out = named->value;
    return true;
}

bool DialogueState::ReadChapter(i64& out) const noexcept {
    out = m_scenario->scenario_id;
    return true;
}

bool DialogueState::PlanCommit(std::span<const DialogueWrite> writes, usize& flag_words) const noexcept {
    flag_words = m_flags->words.size();
    for (const DialogueWrite& write : writes) {
        if (write.kind == DialogueValueKind::Chapter) {
            if (!std::in_range<i32>(write.value)) return false;
            continue;
        }
        if (write.kind == DialogueValueKind::Variable) {
            u64 index = 0;
            const KeyKind kind = ClassifyKey(write.key, index);
            if (kind == KeyKind::Invalid) return false;
            if (kind == KeyKind::Named) {
                if (FindNamedVariable(write.key) == nullptr) return false;
                continue;
            }
            if (index >= static_cast<u64>(m_scenario->variables.size())) return false;
            if (!std::in_range<i32>(write.value)) return false;
            continue;
        }
        if (write.kind == DialogueValueKind::Flag) {
            u64 index = 0;
            const KeyKind kind = ClassifyKey(write.key, index);
            if (kind == KeyKind::Invalid) return false;
            if (kind == KeyKind::Named) {
                if (FindNamedFlag(write.key) == nullptr) return false;
                continue;
            }
            if (!ValidStockFlag(index)) return false;
            if (write.flag) {
                constexpr u32 kFlagWordShift = 6u;
                const u32 bit = static_cast<u32>(index);
                flag_words = std::max(flag_words, static_cast<usize>(bit >> kFlagWordShift) + 1);
            }
            continue;
        }
        return false;
    }
    return true;
}

void DialogueState::ApplyCommit(std::span<const DialogueWrite> writes) noexcept {
    for (const DialogueWrite& write : writes) {
        if (write.kind == DialogueValueKind::Chapter) {
            m_scenario->scenario_id = static_cast<i32>(write.value);
            continue;
        }
        u64 index = 0;
        if (write.kind == DialogueValueKind::Variable) {
            if (ClassifyKey(write.key, index) == KeyKind::Stock) {
                m_scenario->variables[static_cast<usize>(index)] = static_cast<i32>(write.value);
            } else if (NamedVariable* named = FindNamedVariable(write.key)) {
                named->value = write.value;
            }
            continue;
        }
        if (write.kind == DialogueValueKind::Flag) {
            if (ClassifyKey(write.key, index) == KeyKind::Stock) {
                m_flags->SetValue(static_cast<u32>(index), write.flag);
            } else if (NamedFlag* named = FindNamedFlag(write.key)) {
                named->value = write.flag;
            }
        }
    }
}

bool DialogueState::Commit(std::span<const DialogueWrite> writes) noexcept {
    if (writes.empty()) return true;
    try {
        usize flag_words = 0;
        if (!PlanCommit(writes, flag_words)) return false;
        if (flag_words > m_flags->words.size()) {
            m_flags->words.reserve(flag_words);
            m_flags->words.resize(flag_words, u64{0});
        }
        ApplyCommit(writes);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace bof3
