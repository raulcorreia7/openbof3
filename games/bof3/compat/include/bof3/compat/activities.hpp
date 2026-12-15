#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace bof3::compat {

// Native port of Fishing_CatchScore (src/overlays/area/area030/04/area030_04.c).
[[nodiscard]] constexpr std::int32_t fishing_catch_score(std::uint16_t catch_limit, std::uint16_t base_points,
                                                         std::uint16_t length) noexcept {
    if (catch_limit == 0u) return 0;
    if (length >= catch_limit) return base_points;
    const std::int32_t q = (static_cast<std::int32_t>(length) * 10) / static_cast<std::int32_t>(catch_limit);
    return static_cast<std::uint16_t>((static_cast<std::int32_t>(base_points) * q) / 10);
}

// Native port of Fishing_TotalScore (src/overlays/area/area030/04/area030_04.c).
[[nodiscard]] constexpr std::int32_t fishing_total_score(std::span<const std::uint16_t, 32> catch_limits,
                                                         std::span<const std::uint16_t, 32> base_points,
                                                         std::span<const std::uint8_t, 32> best_catches) noexcept {
    std::int32_t total = 0;
    for (std::size_t i = 0; i < 32u; ++i) {
        if (best_catches[i] != 0u) {
            total += fishing_catch_score(catch_limits[i], base_points[i], best_catches[i]);
        }
    }
    return total & 0xFFFF;
}

struct FairyJobSlot {
    std::uint8_t active = 0;
    std::uint8_t type = 0;
    std::uint8_t hunt_stat = 0;
};

// Native port of Fairy_UpdateFoodStock (src/overlays/commu/commu00/00/fairy_village.c).
// Fairy job type 1 == FAIRY_JOB_HUNT; consumes 2 food per active fairy per 5-battle tick.
[[nodiscard]] constexpr std::uint8_t fairy_update_food_stock(std::uint32_t save_battle_count,
                                                             std::uint32_t& last_battle_count,
                                                             std::uint8_t current_food, std::int32_t active_fairy_count,
                                                             std::span<const FairyJobSlot, 20> jobs) noexcept {
    const std::uint32_t dec = (save_battle_count - last_battle_count) / 5u;
    if (static_cast<std::uint16_t>(dec) == 0u) return current_food;
    const std::int32_t doubled = (active_fairy_count & 0xFF) * 2;
    std::int32_t total = 0;
    for (std::size_t i = 0; i < 20u; ++i) {
        if (jobs[i].active != 0u && jobs[i].type == 1u) {
            total += static_cast<std::int32_t>(jobs[i].hunt_stat) + 3;
        }
    }
    const std::int32_t value = static_cast<std::int32_t>(current_food) +
                               (static_cast<std::int16_t>(total) - doubled) * static_cast<std::uint16_t>(dec);
    last_battle_count = save_battle_count;
    if (value < 0) return 0u;
    return value < 100 ? static_cast<std::uint8_t>(value) : 99u;
}

// Native port of Shisu_GetToppingSize (src/overlays/menu/shisu/00/shisu_screen.c).
[[nodiscard]] constexpr std::int32_t shisu_get_topping_size(std::uint8_t mackerel_length) noexcept {
    const std::uint32_t value = mackerel_length;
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
[[nodiscard]] constexpr std::uint8_t shisu_score_dish(std::int32_t topping_size, std::int32_t seeds,
                                                      std::int32_t vinegar, std::int32_t horseradish,
                                                      std::int32_t rounds) noexcept {
    const auto ratio = [](std::int32_t num, std::int32_t den) -> std::int32_t {
        if (den == 0) return 0;
        const std::int32_t s = (den - num > 0) ? (num * 100 / den) : (200 - num * 100 / den);
        return s < 0 ? 0 : s;
    };
    const std::int32_t s0 = ratio((seeds - rounds) * 5, topping_size * 4);
    const std::int32_t s1 = ratio(vinegar * 4, seeds);
    const std::int32_t s2_raw = (2 - rounds > 0) ? (rounds * 25 + 50) : (150 - rounds * 25);
    const std::int32_t s2 = s2_raw < 0 ? 0 : s2_raw;
    const std::int32_t s3 = ratio(seeds - rounds + horseradish, topping_size + vinegar);
    std::int32_t total = topping_size * 10 * s0;
    total += seeds * (s1 * s2 / 100);
    total = (total + s3 * 16) / 100;
    return static_cast<std::uint8_t>(total);
}

} // namespace bof3::compat
