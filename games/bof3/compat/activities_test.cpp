#include <bof3/compat/activities.hpp>

#include <array>
#include <cstdint>
#include <iostream>

#ifdef COMPAT_NATIVE_ACTIVITIES
extern "C" {
std::int32_t compat_native_fishing_catch_score(std::uint8_t row, std::uint16_t catch_limit, std::uint16_t base_points,
                                               std::uint16_t value);
std::int32_t compat_native_fishing_total_score(const std::uint16_t* catch_limits, const std::uint16_t* base_points,
                                               const std::uint8_t* best_catches);
std::uint8_t compat_native_fairy_update_food_stock(std::uint32_t save_battles, std::uint32_t* io_last_battles,
                                                   std::uint8_t current_food, std::int32_t active_count,
                                                   const std::uint8_t* active, const std::uint8_t* types,
                                                   const std::uint8_t* hunt_stats);
std::int32_t compat_native_shisu_get_topping_size(std::uint8_t mackerel_length);
std::uint8_t compat_native_shisu_score_dish(std::int32_t topping_size, std::int32_t seeds, std::int32_t vinegar,
                                            std::int32_t horseradish, std::int32_t rounds);
}
#endif

namespace bof3::compat {

int run_activities_tests() {
    // 1. Fishing_CatchScore & Fishing_TotalScore
    {
        for (std::uint16_t limit : std::array<std::uint16_t, 5>{10u, 37u, 60u, 120u, 250u}) {
            for (std::uint16_t pts : std::array<std::uint16_t, 4>{100u, 350u, 1000u, 2500u}) {
                for (std::uint16_t len = 0u; len <= limit + 20u; len += 3u) {
                    const auto cpp = fishing_catch_score(limit, pts, len);
#ifdef COMPAT_NATIVE_ACTIVITIES
                    const auto nat = compat_native_fishing_catch_score(7u, limit, pts, len);
                    if (cpp != nat) {
                        std::cerr << "Fishing_CatchScore mismatch: limit=" << limit << " pts=" << pts << " len=" << len
                                  << " cpp=" << cpp << " nat=" << nat << '\n';
                        return 1;
                    }
#else
                    (void)cpp;
#endif
                }
            }
        }
        std::array<std::uint16_t, 32> limits{};
        std::array<std::uint16_t, 32> pts{};
        std::array<std::uint8_t, 32> catches{};
        for (std::size_t i = 0; i < 32u; ++i) {
            limits[i] = static_cast<std::uint16_t>(30u + i * 5u);
            pts[i] = static_cast<std::uint16_t>(200u + i * 150u);
            catches[i] = (i % 3u == 0u) ? 0u : static_cast<std::uint8_t>(25u + i * 4u);
        }
        const auto cpp_total = fishing_total_score(limits, pts, catches);
#ifdef COMPAT_NATIVE_ACTIVITIES
        const auto nat_total = compat_native_fishing_total_score(limits.data(), pts.data(), catches.data());
        if (cpp_total != nat_total) {
            std::cerr << "Fishing_TotalScore mismatch: cpp=" << cpp_total << " nat=" << nat_total << '\n';
            return 1;
        }
#else
        if (cpp_total <= 0) return 1;
#endif
    }

    // 2. Fairy_UpdateFoodStock
    {
        for (std::uint32_t delta : std::array<std::uint32_t, 6>{0u, 4u, 5u, 10u, 25u, 55u}) {
            for (int hunters : {0, 1, 3, 6}) {
                for (std::uint8_t food : std::array<std::uint8_t, 4>{0u, 10u, 50u, 95u}) {
                    std::array<FairyJobSlot, 20> jobs{};
                    std::array<std::uint8_t, 20> active{};
                    std::array<std::uint8_t, 20> types{};
                    std::array<std::uint8_t, 20> stats{};
                    for (int i = 0; i < 8; ++i) {
                        jobs[static_cast<std::size_t>(i)] = {1u, static_cast<std::uint8_t>(i < hunters ? 1u : 2u),
                                                             static_cast<std::uint8_t>(i % 4)};
                        active[static_cast<std::size_t>(i)] = 1u;
                        types[static_cast<std::size_t>(i)] = jobs[static_cast<std::size_t>(i)].type;
                        stats[static_cast<std::size_t>(i)] = jobs[static_cast<std::size_t>(i)].hunt_stat;
                    }
                    std::uint32_t cpp_last = 100u;
                    const auto cpp_food = fairy_update_food_stock(100u + delta, cpp_last, food, 8, jobs);
#ifdef COMPAT_NATIVE_ACTIVITIES
                    std::uint32_t nat_last = 100u;
                    const auto nat_food = compat_native_fairy_update_food_stock(
                        100u + delta, &nat_last, food, 8, active.data(), types.data(), stats.data());
                    if (cpp_food != nat_food || cpp_last != nat_last) {
                        std::cerr << "Fairy_UpdateFoodStock mismatch: delta=" << delta << " hunters=" << hunters
                                  << " cpp=(" << int(cpp_food) << "," << cpp_last << ") nat=(" << int(nat_food) << ","
                                  << nat_last << ")\n";
                        return 1;
                    }
#else
                    (void)cpp_food;
#endif
                }
            }
        }
    }

    // 3. Shisu_GetToppingSize (every possible mackerel length 0..255)
    {
        for (int len = 0; len <= 255; ++len) {
            const auto cpp = shisu_get_topping_size(static_cast<std::uint8_t>(len));
            if (cpp < 9 || cpp > 16) return 1;
#ifdef COMPAT_NATIVE_ACTIVITIES
            const auto nat = compat_native_shisu_get_topping_size(static_cast<std::uint8_t>(len));
            if (cpp != nat) {
                std::cerr << "Shisu_GetToppingSize mismatch at len=" << len << " cpp=" << cpp << " nat=" << nat << '\n';
                return 1;
            }
#endif
        }
    }

    // 4. Shisu_ScoreDish (exhaustive grid across topping sizes, seeds, vinegar, horseradish, rounds)
    {
        for (int top : {0, 9, 12, 16}) {
            for (int seeds : {0, 4, 9, 14, 20}) {
                for (int vin : {0, 2, 5, 10}) {
                    for (int root : {0, 2, 4, 8}) {
                        for (int rounds : {0, 1, 2, 4, 8}) {
                            const auto cpp = shisu_score_dish(top, seeds, vin, root, rounds);
#ifdef COMPAT_NATIVE_ACTIVITIES
                            const auto nat = compat_native_shisu_score_dish(top, seeds, vin, root, rounds);
                            if (cpp != nat) {
                                std::cerr << "Shisu_ScoreDish mismatch: top=" << top << " seeds=" << seeds
                                          << " vin=" << vin << " root=" << root << " rounds=" << rounds
                                          << " cpp=" << int(cpp) << " nat=" << int(nat) << '\n';
                                return 1;
                            }
#else
                            (void)cpp;
#endif
                        }
                    }
                }
            }
        }
    }

    return 0;
}

} // namespace bof3::compat
