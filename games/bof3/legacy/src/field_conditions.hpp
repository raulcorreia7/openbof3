#pragma once

#include <bof3/field_story.hpp>

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace bof3::legacy {

using namespace engine::types;

inline constexpr usize condition_length(u32 op) {
    if (op == 0xf0 || op == 0xf1) return 3;
    if (op == 0xf4 || op == 0xf6 || op == 0xf9) return 2;
    return 1;
}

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

    u16 key(u32 selector, u32 value) {
        if (selector == 0 && !chapter) chapter = value;
        if (selector == 8) last_room = std::max(last_room, value);
        if (selector == 2 && bank) return FieldStory::local_flag(*bank, value);
        return static_cast<u16>((selector << 8u) | value);
    }

    void control(ByteSpan row) {
        const auto octet = [&](usize i) { return std::to_integer<u32>(row[i]); };
        const auto op = octet(0);
        if (op == 0xf0 || op == 0xf1 || op == 0xf4) {
            branches.push_back({octet(1), bank});
            auto& clause = guard.clauses.emplace_back();
            if (op != 0xf4) {
                clause.keys.push_back(key(octet(1), octet(2)));
                clause.negate = op == 0xf1;
            }
            return;
        }
        if (op == 0xf9) {
            bank = octet(1);
            return;
        }
        if (op == 0xfa) {
            bank.reset();
            return;
        }
        if (branches.empty()) throw std::runtime_error("unbalanced field condition");
        auto& branch = branches.back();
        auto& clause = guard.clauses.back();
        bank = branch.previous_bank;
        switch (op) {
        case 0xfd:
            clause.negate = !clause.negate;
            break;
        case 0xfe:
        case 0xf5:
            branches.pop_back();
            guard.clauses.pop_back();
            break;
        case 0xf6:
            branch.cases.push_back(key(branch.selector, octet(1)));
            clause.keys.push_back(branch.cases.back());
            break;
        case 0xf7:
            clause.keys = branch.cases;
            clause.negate = true;
            break;
        case 0xf8:
            clause = {};
            break;
        default:
            throw std::runtime_error("unknown field condition");
        }
    }
};

std::vector<FieldLine> field_lines(ByteSpan overlay, usize script_table_offset, u16 ref);

} // namespace bof3::legacy
