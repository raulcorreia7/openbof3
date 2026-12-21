#include <bof3/compat/activities.hpp>
#include <bof3/types.hpp>

#include <array>
#include <iostream>

#ifdef COMPAT_NATIVE_ACTIVITIES
extern "C" {
bof3::i32 compat_native_fishing_catch_score(bof3::u8 row, bof3::u16 catch_limit, bof3::u16 base_points,
                                            bof3::u16 value);
bof3::i32 compat_native_fishing_total_score(const bof3::u16* catch_limits, const bof3::u16* base_points,
                                            const bof3::u8* best_catches);
bof3::u8 compat_native_fairy_update_food_stock(bof3::u32 save_battles, bof3::u32* io_last_battles,
                                               bof3::u8 current_food, bof3::i32 active_count, const bof3::u8* active,
                                               const bof3::u8* types, const bof3::u8* hunt_stats);
bof3::i32 compat_native_shisu_get_topping_size(bof3::u8 mackerel_length);
bof3::u8 compat_native_shisu_score_dish(bof3::i32 topping_size, bof3::i32 seeds, bof3::i32 vinegar,
                                        bof3::i32 horseradish, bof3::i32 rounds);
}
#endif

namespace bof3::compat {

bof3::i32 run_activities_tests() {
    // 1. Fishing_CatchScore & Fishing_TotalScore
    {
        for (bof3::u16 limit : std::array<bof3::u16, 5>{10u, 37u, 60u, 120u, 250u}) {
            for (bof3::u16 pts : std::array<bof3::u16, 4>{100u, 350u, 1000u, 2500u}) {
                for (bof3::u16 len = 0u; len <= limit + 20u; len += 3u) {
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
        std::array<bof3::u16, 32> limits{};
        std::array<bof3::u16, 32> pts{};
        std::array<bof3::u8, 32> catches{};
        for (bof3::usize i = 0; i < 32u; ++i) {
            limits[i] = static_cast<bof3::u16>(30u + i * 5u);
            pts[i] = static_cast<bof3::u16>(200u + i * 150u);
            catches[i] = (i % 3u == 0u) ? 0u : static_cast<bof3::u8>(25u + i * 4u);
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
        for (bof3::u32 delta : std::array<bof3::u32, 6>{0u, 4u, 5u, 10u, 25u, 55u}) {
            for (bof3::i32 hunters : {0, 1, 3, 6}) {
                for (bof3::u8 food : std::array<bof3::u8, 4>{0u, 10u, 50u, 95u}) {
                    std::array<FairyJobSlot, 20> jobs{};
                    std::array<bof3::u8, 20> active{};
                    std::array<bof3::u8, 20> types{};
                    std::array<bof3::u8, 20> stats{};
                    for (bof3::i32 i = 0; i < 8; ++i) {
                        jobs[static_cast<bof3::usize>(i)] = {1u, static_cast<bof3::u8>(i < hunters ? 1u : 2u),
                                                             static_cast<bof3::u8>(i % 4)};
                        active[static_cast<bof3::usize>(i)] = 1u;
                        types[static_cast<bof3::usize>(i)] = jobs[static_cast<bof3::usize>(i)].type;
                        stats[static_cast<bof3::usize>(i)] = jobs[static_cast<bof3::usize>(i)].hunt_stat;
                    }
                    bof3::u32 cpp_last = 100u;
                    const auto cpp_food = fairy_update_food_stock(100u + delta, cpp_last, food, 8, jobs);
#ifdef COMPAT_NATIVE_ACTIVITIES
                    bof3::u32 nat_last = 100u;
                    const auto nat_food = compat_native_fairy_update_food_stock(
                        100u + delta, &nat_last, food, 8, active.data(), types.data(), stats.data());
                    if (cpp_food != nat_food || cpp_last != nat_last) {
                        std::cerr << "Fairy_UpdateFoodStock mismatch: delta=" << delta << " hunters=" << hunters
                                  << " cpp=(" << bof3::i32(cpp_food) << "," << cpp_last << ") nat=("
                                  << bof3::i32(nat_food) << "," << nat_last << ")\n";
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
        for (bof3::i32 len = 0; len <= 255; ++len) {
            const auto cpp = shisu_get_topping_size(static_cast<bof3::u8>(len));
            if (cpp < 9 || cpp > 16) return 1;
#ifdef COMPAT_NATIVE_ACTIVITIES
            const auto nat = compat_native_shisu_get_topping_size(static_cast<bof3::u8>(len));
            if (cpp != nat) {
                std::cerr << "Shisu_GetToppingSize mismatch at len=" << len << " cpp=" << cpp << " nat=" << nat << '\n';
                return 1;
            }
#endif
        }
    }

    // 4. Shisu_ScoreDish (exhaustive grid across topping sizes, seeds, vinegar, horseradish, rounds)
    {
        for (bof3::i32 top : {0, 9, 12, 16}) {
            for (bof3::i32 seeds : {0, 4, 9, 14, 20}) {
                for (bof3::i32 vin : {0, 2, 5, 10}) {
                    for (bof3::i32 root : {0, 2, 4, 8}) {
                        for (bof3::i32 rounds : {0, 1, 2, 4, 8}) {
                            const auto cpp = shisu_score_dish(top, seeds, vin, root, rounds);
#ifdef COMPAT_NATIVE_ACTIVITIES
                            const auto nat = compat_native_shisu_score_dish(top, seeds, vin, root, rounds);
                            if (cpp != nat) {
                                std::cerr << "Shisu_ScoreDish mismatch: top=" << top << " seeds=" << seeds
                                          << " vin=" << vin << " root=" << root << " rounds=" << rounds
                                          << " cpp=" << bof3::i32(cpp) << " nat=" << bof3::i32(nat) << '\n';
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
