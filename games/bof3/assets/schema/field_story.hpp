#pragma once

#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace bof3 {
using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::u16;
using ::core::u32;
using ::core::usize;
struct FieldStory {
    static constexpr usize kScriptVarCount = 4u;
    static constexpr u32 kLocalFlagBit = 0x8000u;
    static constexpr u32 kLocalFlagBankShift = 6u;
    static constexpr u32 kLocalFlagBankMask = 0x7fffu;
    static constexpr u32 kLocalFlagBitMask = 63u;
    static constexpr u32 kLocalConditionBase = 0x0200u;
    static constexpr u32 kGroupShift = 8u;
    static constexpr u32 kValueMask = 255u;
    static constexpr u32 kGroupScriptVarFirst = 3u;
    static constexpr u32 kGroupScriptVar1 = 4u;
    static constexpr u32 kGroupScriptVar2 = 5u;
    static constexpr u32 kGroupScriptVarLast = 6u;
    static constexpr u32 kGroupScene = 7u;
    static constexpr u32 kGroupRoom = 8u;
    static constexpr u32 kGroupSpecialFlag = 9u;
    static constexpr u16 kSpecialFlagKey = 0x0901u;
    static constexpr u32 kGroupLeader = 11u;
    static constexpr u32 kGroupChapterMax = 14u;

    Opt<u32> chapter;
    std::vector<u16> conditions;
    u32 scene = 0;
    u32 step = 0;
    Opt<u32> scenario;
    Opt<u32> room{};
    Opt<u32> leader{}; // Derived from the current party, independent of player-edited names.
    std::array<i32, kScriptVarCount> script_vars{};
    // Keep chapter-local flags distinct even when a branch queries another chapter.
    static constexpr u16 LocalFlag(u32 bank, u32 bit) {
        return static_cast<u16>(kLocalFlagBit | (bank << kLocalFlagBankShift) | bit);
    }

    void SetScriptVar(u32 index, i32 value) noexcept {
        if (index < script_vars.size()) script_vars[index] = value;
    }

    void IncScriptVar(u32 index, i32 delta = 1) noexcept {
        if (index >= script_vars.size()) return;
        constexpr i64 kLow = std::numeric_limits<i32>::min();
        constexpr i64 kHigh = std::numeric_limits<i32>::max();
        const i64 next = static_cast<i64>(script_vars[index]) + static_cast<i64>(delta);
        script_vars[index] = static_cast<i32>(std::clamp(next, kLow, kHigh));
    }

    [[nodiscard]] bool HasCondition(u16 flag) const { return std::ranges::contains(conditions, flag); }

    [[nodiscard]] bool TestLocalFlag(u16 key, u32 current) const {
        const u32 bank = (key & kLocalFlagBankMask) >> kLocalFlagBankShift;
        return HasCondition(key) || ((!chapter || current == bank) &&
                                     HasCondition(static_cast<u16>(kLocalConditionBase | (key & kLocalFlagBitMask))));
    }

    [[nodiscard]] bool TestScriptVar(u16 key, u32 group, u32 value) const {
        if (HasCondition(key)) return true;
        const bool any_static =
            std::ranges::any_of(conditions, [&](u16 flag) { return (u32{flag} >> kGroupShift) == group; });
        return !any_static && std::cmp_equal(script_vars[group - kGroupScriptVarFirst], value);
    }

    [[nodiscard]] bool Test(u16 key, u32 initial_chapter, u32 current_room) const {
        const u32 current = chapter.value_or(initial_chapter);
        const u32 group = key >> kGroupShift;
        const u32 value = key & kValueMask;
        if (key & kLocalFlagBit) return TestLocalFlag(key, current);
        if (group >= kGroupScriptVarFirst && group <= kGroupScriptVarLast) return TestScriptVar(key, group, value);
        switch (group) {
        case 0:
            return current == value;
        case 2:
            return HasCondition(key) || HasCondition(LocalFlag(current, value));
        case kGroupScene:
            return scene == value;
        case kGroupRoom:
            return current_room == value;
        case kGroupSpecialFlag:
            return HasCondition(kSpecialFlagKey) == (value == 1);
        case kGroupLeader:
            return leader ? *leader == value : HasCondition(key);
        case kGroupChapterMax:
            return current <= value;
        default:
            return HasCondition(key);
        }
    }

    [[nodiscard]] bool SameProgress(const FieldStory& other) const {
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

    [[nodiscard]] bool Matches(const FieldStory& story, u32 initial_chapter, u32 room) const {
        const auto test = [&](u16 key) { return story.Test(key, initial_chapter, room); };
        return std::ranges::all_of(clauses, [&](const FieldClause& clause) {
            return std::ranges::any_of(clause.keys, test) != clause.negate;
        });
    }
};

} // namespace bof3
