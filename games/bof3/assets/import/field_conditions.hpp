#pragma once

#include <bof3/assets/schema/field_story.hpp>

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace bof3::assets::import {

using ::core::ByteSpan;
using ::core::Opt;
using ::core::u16;
using ::core::u32;
using ::core::usize;
// GAME + 0xe73c uses the same branch instructions for spawns and dialogue.
// Lower both to conjunctive guards so the game can change state without the adapter.
struct SpawnState {
    struct Branch {
        u32 selector;
        Opt<u32> previous_bank;
        std::vector<u16> cases{};
    };
    FieldGuard guard;
    std::vector<Branch> branches;
    Opt<u32> chapter, bank;
    u32 last_room = 0;

    inline static constexpr u32 kChapterSelector = 0u;
    inline static constexpr u32 kLocalFlagSelector = 2u;
    inline static constexpr u32 kLastRoomSelector = 8u;
    inline static constexpr u32 kSelectorShiftBits = 8u;
    inline static constexpr u32 kOpIfEqual = 0xf0u;
    inline static constexpr u32 kOpIfNotEqual = 0xf1u;
    inline static constexpr u32 kOpSwitch = 0xf4u;
    inline static constexpr u32 kOpEndSwitch = 0xf5u;
    inline static constexpr u32 kOpCase = 0xf6u;
    inline static constexpr u32 kOpDefault = 0xf7u;
    inline static constexpr u32 kOpUnconditional = 0xf8u;
    inline static constexpr u32 kOpSetBank = 0xf9u;
    inline static constexpr u32 kOpClearBank = 0xfau;
    inline static constexpr u32 kOpElse = 0xfdu;
    inline static constexpr u32 kOpEndIf = 0xfeu;

    u16 Key(u32 selector, u32 value) {
        if (selector == kChapterSelector && !chapter) chapter = value;
        if (selector == kLastRoomSelector) last_room = std::max(last_room, value);
        if (selector == kLocalFlagSelector && bank) return FieldStory::LocalFlag(*bank, value);
        return static_cast<u16>((selector << kSelectorShiftBits) | value);
    }

    void Control(ByteSpan row) {
        const auto octet = [&](usize i) { return std::to_integer<u32>(row[i]); };
        const auto op = octet(0);
        if (op == kOpIfEqual || op == kOpIfNotEqual || op == kOpSwitch) {
            branches.push_back({octet(1), bank});
            auto& clause = guard.clauses.emplace_back();
            if (op != kOpSwitch) {
                clause.keys.push_back(Key(octet(1), octet(2)));
                clause.negate = op == kOpIfNotEqual;
            }
            return;
        }
        if (op == kOpSetBank) {
            bank = octet(1);
            return;
        }
        if (op == kOpClearBank) {
            bank.reset();
            return;
        }
        if (branches.empty()) throw std::runtime_error("unbalanced field condition");
        auto& branch = branches.back();
        auto& clause = guard.clauses.back();
        bank = branch.previous_bank;
        switch (op) {
        case kOpElse:
            clause.negate = !clause.negate;
            break;
        case kOpEndIf:
        case kOpEndSwitch:
            branches.pop_back();
            guard.clauses.pop_back();
            break;
        case kOpCase:
            branch.cases.push_back(Key(branch.selector, octet(1)));
            clause.keys.push_back(branch.cases.back());
            break;
        case kOpDefault:
            clause.keys = branch.cases;
            clause.negate = true;
            break;
        case kOpUnconditional:
            clause = {};
            break;
        default:
            throw std::runtime_error("unknown field condition");
        }
    }
};

} // namespace bof3::assets::import
