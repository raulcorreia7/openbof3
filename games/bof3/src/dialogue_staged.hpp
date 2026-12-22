#pragma once

#include <bof3/dialogue.hpp>

#include <limits>
#include <string_view>
#include <vector>

namespace bof3 {

constexpr u32 kDefaultBranchSteps = 1024;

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

constexpr bool compare_dialogue_values(DialogueCompare op, i64 lhs, i64 rhs, bool& out) noexcept {
    switch (op) {
    case DialogueCompare::Equal:
        out = lhs == rhs;
        return true;
    case DialogueCompare::NotEqual:
        out = lhs != rhs;
        return true;
    case DialogueCompare::Less:
        out = lhs < rhs;
        return true;
    case DialogueCompare::LessEqual:
        out = lhs <= rhs;
        return true;
    case DialogueCompare::Greater:
        out = lhs > rhs;
        return true;
    case DialogueCompare::GreaterEqual:
        out = lhs >= rhs;
        return true;
    }
    return false;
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

} // namespace bof3
