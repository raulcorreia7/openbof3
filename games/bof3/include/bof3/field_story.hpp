#pragma once

#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace bof3 {
using namespace engine::types;

struct FieldStory {
    Opt<u32> chapter;
    std::vector<u16> conditions;
    u32 scene = 0;
    u32 step = 0;
    Opt<u32> scenario;
    Opt<u32> room{};
    Opt<u32> leader{}; // Derived from the current party, independent of player-edited names.
    std::array<i32, 4> script_vars{};
    // Keep chapter-local flags distinct even when a branch queries another chapter.
    static constexpr u16 local_flag(u32 bank, u32 bit) { return static_cast<u16>(0x8000u | (bank << 6u) | bit); }

    void set_script_var(u32 index, i32 value) noexcept {
        if (index < script_vars.size()) script_vars[index] = value;
    }

    void inc_script_var(u32 index, i32 delta = 1) noexcept {
        if (index >= script_vars.size()) return;
        constexpr i64 low = std::numeric_limits<i32>::min();
        constexpr i64 high = std::numeric_limits<i32>::max();
        const i64 next = static_cast<i64>(script_vars[index]) + static_cast<i64>(delta);
        script_vars[index] = static_cast<i32>(std::clamp(next, low, high));
    }

    [[nodiscard]] bool test(u16 key, u32 initial_chapter, u32 current_room) const {
        const u32 current = chapter.value_or(initial_chapter);
        const auto has = [&](u16 flag) { return std::ranges::contains(conditions, flag); };
        const u32 group = key >> 8u;
        const u32 value = key & 255u;
        if (key & 0x8000u) {
            const u32 bank = (key & 0x7fffu) >> 6u;
            return has(key) || ((!chapter || current == bank) && has(static_cast<u16>(0x0200u | (key & 63u))));
        }
        switch (group) {
        case 0:
            return current == value;
        case 2:
            return has(key) || has(local_flag(current, value));
        case 3:
        case 4:
        case 5:
        case 6: {
            if (has(key)) return true;
            const bool any_static =
                std::ranges::any_of(conditions, [&](u16 flag) { return (u32{flag} >> 8u) == group; });
            return !any_static && std::cmp_equal(script_vars[group - 3u], value);
        }
        case 7:
            return scene == value;
        case 8:
            return current_room == value;
        case 9:
            return has(0x0901) == (value == 1);
        case 11:
            return leader ? *leader == value : has(key);
        case 14:
            return current <= value;
        default:
            return has(key);
        }
    }

    [[nodiscard]] bool same_progress(const FieldStory& other) const {
        return chapter == other.chapter && scene == other.scene && step == other.step && scenario == other.scenario &&
               conditions == other.conditions && script_vars == other.script_vars;
    }

    bool operator==(const FieldStory&) const = default;
};

// Each enclosing branch must match. Multiple values in a clause are alternative cases.
struct FieldClause {
    std::vector<u16> keys;
    bool negate = false;
};

struct FieldGuard {
    std::vector<FieldClause> clauses;

    [[nodiscard]] bool matches(const FieldStory& story, u32 initial_chapter, u32 room) const {
        const auto test = [&](u16 key) { return story.test(key, initial_chapter, room); };
        return std::ranges::all_of(clauses, [&](const FieldClause& clause) {
            return std::ranges::any_of(clause.keys, test) != clause.negate;
        });
    }
};

} // namespace bof3
