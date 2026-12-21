#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Native port of Fishing_CatchScore (src/overlays/area/area030/04/area030_04.c).
[[nodiscard]] constexpr i32 fishing_catch_score(u16 catch_limit, u16 base_points, u16 length) noexcept {
    if (catch_limit == 0u) return 0;
    if (length >= catch_limit) return base_points;
    const i32 q = (static_cast<i32>(length) * 10) / static_cast<i32>(catch_limit);
    return static_cast<u16>((static_cast<i32>(base_points) * q) / 10);
}

// Native port of Fishing_TotalScore (src/overlays/area/area030/04/area030_04.c).
[[nodiscard]] constexpr i32 fishing_total_score(std::span<const u16, 32> catch_limits,
                                                std::span<const u16, 32> base_points,
                                                std::span<const u8, 32> best_catches) noexcept {
    i32 total = 0;
    for (usize i = 0; i < 32u; ++i) {
        if (best_catches[i] != 0u) {
            total += fishing_catch_score(catch_limits[i], base_points[i], best_catches[i]);
        }
    }
    return total & 0xFFFF;
}

struct FairyJobSlot {
    u8 active = 0;
    u8 type = 0;
    u8 hunt_stat = 0;
};

// Native port of Fairy_UpdateFoodStock (src/overlays/commu/commu00/00/fairy_village.c).
// Fairy job type 1 == FAIRY_JOB_HUNT; consumes 2 food per active fairy per 5-battle tick.
[[nodiscard]] constexpr u8 fairy_update_food_stock(u32 save_battle_count, u32& last_battle_count, u8 current_food,
                                                   i32 active_fairy_count,
                                                   std::span<const FairyJobSlot, 20> jobs) noexcept {
    const u32 dec = (save_battle_count - last_battle_count) / 5u;
    if (static_cast<u16>(dec) == 0u) return current_food;
    const i32 doubled = (active_fairy_count & 0xFF) * 2;
    i32 total = 0;
    for (usize i = 0; i < 20u; ++i) {
        if (jobs[i].active != 0u && jobs[i].type == 1u) {
            total += static_cast<i32>(jobs[i].hunt_stat) + 3;
        }
    }
    const i32 value = static_cast<i32>(current_food) + (static_cast<i16>(total) - doubled) * static_cast<u16>(dec);
    last_battle_count = save_battle_count;
    if (value < 0) return 0u;
    return value < 100 ? static_cast<u8>(value) : 99u;
}

// Native port of Shisu_GetToppingSize (src/overlays/menu/shisu/00/shisu_screen.c).
[[nodiscard]] constexpr i32 shisu_get_topping_size(u8 mackerel_length) noexcept {
    const u32 value = mackerel_length;
    if (value < 0x26u) return 9;
    if (value - 0x26u < 2u) return 10;
    if (value - 0x28u < 5u) return 11;
    if (value - 0x2Du < 5u) return 12;
    if (value - 0x32u < 10u) return 13;
    if (value - 0x3Cu < 5u) return 14;
    if (value - 0x41u < 3u) return 15;
    return 16;
}

// Native port of Shisu_ScoreDish (src/overlays/menu/shisu/00/shisu_screen.c).
[[nodiscard]] constexpr u8 shisu_score_dish(i32 topping_size, i32 seeds, i32 vinegar, i32 horseradish,
                                            i32 rounds) noexcept {
    const auto ratio = [](i32 num, i32 den) -> i32 {
        if (den == 0) return 0;
        const i32 s = (den - num > 0) ? (num * 100 / den) : (200 - num * 100 / den);
        return s < 0 ? 0 : s;
    };
    const i32 s0 = ratio((seeds - rounds) * 5, topping_size * 4);
    const i32 s1 = ratio(vinegar * 4, seeds);
    const i32 s2_raw = (2 - rounds > 0) ? (rounds * 25 + 50) : (150 - rounds * 25);
    const i32 s2 = s2_raw < 0 ? 0 : s2_raw;
    const i32 s3 = ratio(seeds - rounds + horseradish, topping_size + vinegar);
    i32 total = topping_size * 10 * s0;
    total += seeds * (s1 * s2 / 100);
    total = (total + s3 * 16) / 100;
    return static_cast<u8>(total);
}

} // namespace bof3::compat
