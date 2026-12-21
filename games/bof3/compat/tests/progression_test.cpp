#include <bof3/compat/progression.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <utility>

#ifdef COMPAT_NATIVE_PROGRESSION
  #include <bof3/ability_rules.hpp>

  #include "ability_session.h"

const bof3::AbilityRules& session_abilities() {
    static const bof3::AbilityRules rules;
    return rules;
}

extern "C" {
int check_abilities(void);
std::int32_t compat_native_exp_for_level(const std::uint16_t* intervals, std::uint8_t count, std::uint8_t level);
std::int32_t compat_native_add_resistance(std::uint8_t* counter, std::int32_t delta);
std::uint32_t compat_native_add_percent(std::uint8_t* value, std::uint8_t delta);
std::int32_t compat_native_ability_get_cost(std::uint8_t base_cost, std::uint8_t acc0, std::uint8_t acc1,
                                            std::uint8_t mode);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

int run_progression_compat_test() {
    using namespace bof3::compat;

    // Smoke checks.
    {
        constexpr std::array<std::uint16_t, 5> intervals{0u, 12u, 28u, 55u, 90u};
        if (exp_for_level(intervals, 0u) != 0) return fail("exp_for_level(0) mismatch"), 1;
        if (exp_for_level(intervals, 3u) != 40) return fail("exp_for_level(3) mismatch"), 1;
        if (exp_for_level(intervals, 100u) != -1) return fail("exp_for_level(100) mismatch"), 1;
        if (ability_ap_cost(5u, true, false) != 3u) return fail("Spirit Ring AP cost mismatch"), 1;
        if (ability_ap_cost(5u, false, true) != 4u) return fail("Shaman's Ring AP cost mismatch"), 1;
        if (ability_ap_cost(5u, true, true) != 3u) return fail("Spirit Ring priority mismatch"), 1;
    }

#ifdef COMPAT_NATIVE_PROGRESSION
    if (!check_abilities()) return fail("Ability list, learning or cost mismatch"), 1;
    // 1. Char_GetExpForLevel across all levels 0..110.
    std::array<std::uint16_t, 99> intervals{};
    for (std::size_t i = 0; i < intervals.size(); ++i) {
        intervals[i] = static_cast<std::uint16_t>(i * 37u + (i % 7u) * 11u);
    }
    for (int lv = 0; lv <= 110; ++lv) {
        const auto level = static_cast<std::uint8_t>(lv);
        const std::int32_t cpp = exp_for_level(intervals, level);
        const std::int32_t native = compat_native_exp_for_level(intervals.data(), 99u, level);
        if (cpp != native) {
            std::cerr << "Char_GetExpForLevel mismatch at level=" << lv << " cpp=" << cpp << " native=" << native
                      << '\n';
            return 1;
        }
    }

    // 2. Char_AddResistance across every starting rank 0..7 and delta -5..+5.
    for (std::uint8_t start = 0; start <= 7u; ++start) {
        for (int d = -5; d <= 5; ++d) {
            std::uint8_t cpp_rank = start;
            std::uint8_t native_rank = start;
            const std::int32_t cpp_ret = add_resistance(cpp_rank, static_cast<std::int8_t>(d));
            const std::int32_t native_ret = compat_native_add_resistance(&native_rank, d);
            if (cpp_ret != native_ret || cpp_rank != native_rank) {
                std::cerr << "Char_AddResistance mismatch start=" << int(start) << " delta=" << d << " cpp=(" << cpp_ret
                          << "," << int(cpp_rank) << ") native=(" << native_ret << "," << int(native_rank) << ")\n";
                return 1;
            }
        }
    }

    // 3. Char_AddPercent across every starting value 0..100 and delta.
    for (std::uint8_t start = 0; start <= 100u; ++start) {
        for (int d = -20; d <= 40; d += 5) {
            std::uint8_t cpp_val = start;
            std::uint8_t native_val = start;
            const auto delta_byte = static_cast<std::uint8_t>(static_cast<std::int8_t>(d));
            const std::uint32_t cpp_ret = add_percent(cpp_val, delta_byte);
            const std::uint32_t native_ret = compat_native_add_percent(&native_val, delta_byte);
            if (cpp_ret != native_ret || cpp_val != native_val) {
                std::cerr << "Char_AddPercent mismatch start=" << int(start) << " delta=" << d << " cpp=(" << cpp_ret
                          << "," << int(cpp_val) << ") native=(" << native_ret << "," << int(native_val) << ")\n";
                return 1;
            }
        }
    }

    // 4. Char_AbilityGetCost across all base costs 0..255, accessory combos, and field/battle modes.
    constexpr std::array<std::uint8_t, 4> kAccs{0u, 10u, kAccessoryShamansRing, kAccessorySpiritRing};
    for (std::uint8_t mode = 0; mode < 2u; ++mode) {
        for (std::uint8_t acc0 : kAccs) {
            for (std::uint8_t acc1 : kAccs) {
                const bool spirit = acc0 == kAccessorySpiritRing || acc1 == kAccessorySpiritRing;
                const bool shaman = acc0 == kAccessoryShamansRing || acc1 == kAccessoryShamansRing;
                for (unsigned cost = 0; cost <= 255u; ++cost) {
                    const std::uint32_t cpp = ability_ap_cost(cost, spirit, shaman);
                    const std::int32_t native =
                        compat_native_ability_get_cost(static_cast<std::uint8_t>(cost), acc0, acc1, mode);
                    if (std::cmp_not_equal(cpp, native)) {
                        std::cerr << "Char_AbilityGetCost mismatch cost=" << cost << " acc=(" << int(acc0) << ","
                                  << int(acc1) << ") mode=" << int(mode) << " cpp=" << cpp << " native=" << native
                                  << '\n';
                        return 1;
                    }
                }
            }
        }
    }

    std::cout << "Matched native Char_GetExpForLevel, Char_AddResistance, Char_AddPercent, and Char_AbilityGetCost\n";
#endif
    return 0;
}
