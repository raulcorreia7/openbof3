#pragma once

// [bof3:dauna_mine.triggers] Source: SCENA00 (emi/scenario/scena00/00 :: Scene_TestStepTrigger)
#include <bof3/assets/schema/types.hpp>

#include <array>
#include <span>
#include <utility>
#include <vector>

namespace bof3 {

// These two steps inspect the attempted column, independent of the party's Y position.
struct MineTriggers {
    struct Effect {
        u32 scene{};
        bool blocks_step{}, script_active{};
    };

    struct Rule {
        u32 area{}, column{};
        i32 room{};
        u32 flag{};
        bool required{};
        Effect effect{};
    };

    static constexpr std::array kDefaults{
        Rule{2, 43, -1, 6, true, {.scene = 7, .blocks_step = false, .script_active = false}},
        Rule{24, 20, 0, 7, false, {.scene = 6, .blocks_step = true, .script_active = true}},
    };

    // Each world owns its ordered rules. The first matching step wins.
    std::vector<Rule> rules{kDefaults.begin(), kDefaults.end()};

    [[nodiscard]] Effect Test(u32 area, u32 room, i32 column, std::span<const u8> flags) const noexcept {
        for (const auto& rule : rules) {
            if (area != rule.area || std::cmp_not_equal(column, rule.column)) continue;
            if (rule.room >= 0 && std::cmp_not_equal(room, rule.room)) continue;
            const auto index = rule.flag / 8;
            if (index >= flags.size()) continue;
            const bool set = (flags[index] & (1u << (rule.flag % 8))) != 0;
            if (set == rule.required) return rule.effect;
        }
        return {};
    }
};

} // namespace bof3
