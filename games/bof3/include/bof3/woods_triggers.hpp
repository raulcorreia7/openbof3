#pragma once

#include <bof3/trigger_axis.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace bof3 {

// Cedar Woods through Mount Glaus. A missing write preserves the running area script.
struct WoodsEvent {
    unsigned scene{}, sub_step{}, warp_area{};
    float warp_x{}, warp_y{};
    unsigned warp_facing{}, set_flag{};
    bool blocks_step{}, script_active{};
    int request{-1}, signal{-1};
    bool preserve_sub_step{}, door_sound{}, switch_entry{};
};

struct WoodsTriggers {
    struct Input {
        unsigned area;
        double x, y;
        int facing; // Negative for a movement test rather than a cell interaction.
        std::uint64_t flags;
    };

    struct Rule {
        unsigned area;
        AxisRange x, y;
        std::uint64_t required, forbidden;
        WoodsEvent effect;
        int facing;
    };

    static constexpr std::array defaults{
        Rule{10,
             AxisRange::exact(105.5f),
             AxisRange::half_open(6, 8),
             0,
             1u << 28,
             {.scene = 20, .blocks_step = true, .script_active = true},
             -1},
        Rule{7,
             AxisRange::exact_or(1, 0.5f),
             AxisRange::closed(19, 21.5f),
             0,
             1u << 27,
             {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true},
             -1},
        Rule{7,
             AxisRange::closed(21, 22.5f),
             AxisRange::exact_or(1, 0.5f),
             0,
             1u << 27,
             {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true},
             -1},
        Rule{7,
             AxisRange::exact_or(39, 39.5f),
             AxisRange::closed(24, 25.5f),
             0,
             1u << 27,
             {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true},
             -1},
        Rule{8,
             AxisRange::exact(84.5f),
             AxisRange::half_open(28, 30),
             0,
             1u << 6,
             {.scene = 21, .blocks_step = true, .script_active = true, .preserve_sub_step = true, .door_sound = true},
             -1},
        Rule{8,
             AxisRange::closed(85.5f, 86.5f),
             AxisRange::closed(28, 29.5f),
             1u << 6,
             1u << 5,
             {.warp_area = 8,
              .warp_x = 52,
              .warp_y = 23.5f,
              .warp_facing = 0x83u,
              .blocks_step = true,
              .script_active = true,
              .preserve_sub_step = true,
              .switch_entry = true},
             -1},
        Rule{19,
             AxisRange::closed(26, 28.5f),
             AxisRange::closed(26, 29.5f),
             1u << 27,
             1u << 2,
             {.scene = 3, .blocks_step = true, .script_active = true, .request = 30},
             -1},
        Rule{19,
             AxisRange::exact(22),
             AxisRange::closed(12, 13.5f),
             1u << 2,
             1u << 3,
             {.scene = 3, .sub_step = 10, .blocks_step = true, .script_active = true, .request = 0},
             -1},
        Rule{23,
             AxisRange::closed(72, 73.5f),
             AxisRange::closed(12.5f, 13.5f),
             0,
             1u << 10,
             {.warp_area = 23,
              .warp_x = 24,
              .warp_y = 24,
              .warp_facing = 0x82u,
              .blocks_step = true,
              .script_active = true,
              .request = 0,
              .signal = 7,
              .preserve_sub_step = true},
             -1},
        Rule{22,
             AxisRange::closed(81, 82),
             AxisRange::closed(31.5f, 32),
             1u << 12,
             1u << 13,
             {.sub_step = 8,
              .warp_area = 22,
              .warp_x = 5.5f,
              .warp_y = 20,
              .warp_facing = 0x80u,
              .blocks_step = true,
              .request = 0},
             -1},
        Rule{22,
             AxisRange::exact_or(2.5f, 48),
             AxisRange::closed(7, 8.5f),
             (1u << 12) | (1u << 13),
             1u << 15,
             {.sub_step = 11,
              .warp_area = 22,
              .warp_x = 69,
              .warp_y = 11.5f,
              .warp_facing = 0x81u,
              .blocks_step = true,
              .script_active = true,
              .request = 0},
             -1},
        Rule{22,
             AxisRange::exact(61),
             AxisRange::closed(10, 11.5f),
             (1u << 12) | (1u << 13) | (1u << 15),
             (1u << 16) | (1u << 18),
             {.sub_step = 18, .blocks_step = true, .script_active = true},
             -1},
        Rule{96,
             AxisRange::exact_or(1, 1.5f),
             AxisRange::closed(17, 18.5f),
             0,
             0,
             {.set_flag = 24, .preserve_sub_step = true},
             -1},
        Rule{8,
             AxisRange::cell_range(50, 51),
             AxisRange::cell(22),
             1u << 3,
             1u << 4,
             {.scene = 5, .blocks_step = true, .script_active = true},
             7},
    };

    std::vector<Rule> rules{defaults.begin(), defaults.end()};

    [[nodiscard]] static constexpr WoodsEvent test(std::span<const Rule> entries, Input input) noexcept {
        for (const auto& rule : entries) {
            if (rule.area != input.area || rule.facing != input.facing) continue;
            if ((input.flags & rule.required) != rule.required || (input.flags & rule.forbidden)) continue;
            if (rule.x.matches(input.x) && rule.y.matches(input.y)) return rule.effect;
        }
        return {};
    }
};

} // namespace bof3
