#include <bof3/compat/progression.hpp>
#include <bof3/types.hpp>

#include <array>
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
bof3::i32 check_abilities(void);
bof3::i32 compat_native_exp_for_level(const bof3::u16* intervals, bof3::u8 count, bof3::u8 level);
bof3::i32 compat_native_add_resistance(bof3::u8* counter, bof3::i32 delta);
bof3::u32 compat_native_add_percent(bof3::u8* value, bof3::u8 delta);
bof3::i32 compat_native_ability_get_cost(bof3::u8 base_cost, bof3::u8 acc0, bof3::u8 acc1, bof3::u8 mode);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

bof3::i32 run_progression_compat_test() {
    using namespace bof3::compat;

    // Smoke checks.
    {
        constexpr std::array<bof3::u16, 5> intervals{0u, 12u, 28u, 55u, 90u};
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
    std::array<bof3::u16, 99> intervals{};
    for (bof3::usize i = 0; i < intervals.size(); ++i) {
        intervals[i] = static_cast<bof3::u16>(i * 37u + (i % 7u) * 11u);
    }
    for (bof3::i32 lv = 0; lv <= 110; ++lv) {
        const auto level = static_cast<bof3::u8>(lv);
        const bof3::i32 cpp = exp_for_level(intervals, level);
        const bof3::i32 native = compat_native_exp_for_level(intervals.data(), 99u, level);
        if (cpp != native) {
            std::cerr << "Char_GetExpForLevel mismatch at level=" << lv << " cpp=" << cpp << " native=" << native
                      << '\n';
            return 1;
        }
    }

    // 2. Char_AddResistance across every starting rank 0..7 and delta -5..+5.
    for (bof3::u8 start = 0; start <= 7u; ++start) {
        for (bof3::i32 d = -5; d <= 5; ++d) {
            bof3::u8 cpp_rank = start;
            bof3::u8 native_rank = start;
            const bof3::i32 cpp_ret = add_resistance(cpp_rank, static_cast<bof3::i8>(d));
            const bof3::i32 native_ret = compat_native_add_resistance(&native_rank, d);
            if (cpp_ret != native_ret || cpp_rank != native_rank) {
                std::cerr << "Char_AddResistance mismatch start=" << bof3::i32(start) << " delta=" << d << " cpp=("
                          << cpp_ret << "," << bof3::i32(cpp_rank) << ") native=(" << native_ret << ","
                          << bof3::i32(native_rank) << ")\n";
                return 1;
            }
        }
    }

    // 3. Char_AddPercent across every starting value 0..100 and delta.
    for (bof3::u8 start = 0; start <= 100u; ++start) {
        for (bof3::i32 d = -20; d <= 40; d += 5) {
            bof3::u8 cpp_val = start;
            bof3::u8 native_val = start;
            const auto delta_byte = static_cast<bof3::u8>(static_cast<bof3::i8>(d));
            const bof3::u32 cpp_ret = add_percent(cpp_val, delta_byte);
            const bof3::u32 native_ret = compat_native_add_percent(&native_val, delta_byte);
            if (cpp_ret != native_ret || cpp_val != native_val) {
                std::cerr << "Char_AddPercent mismatch start=" << bof3::i32(start) << " delta=" << d << " cpp=("
                          << cpp_ret << "," << bof3::i32(cpp_val) << ") native=(" << native_ret << ","
                          << bof3::i32(native_val) << ")\n";
                return 1;
            }
        }
    }

    // 4. Char_AbilityGetCost across all base costs 0..255, accessory combos, and field/battle modes.
    constexpr std::array<bof3::u8, 4> kAccs{0u, 10u, kAccessoryShamansRing, kAccessorySpiritRing};
    for (bof3::u8 mode = 0; mode < 2u; ++mode) {
        for (bof3::u8 acc0 : kAccs) {
            for (bof3::u8 acc1 : kAccs) {
                const bool spirit = acc0 == kAccessorySpiritRing || acc1 == kAccessorySpiritRing;
                const bool shaman = acc0 == kAccessoryShamansRing || acc1 == kAccessoryShamansRing;
                for (bof3::u32 cost = 0; cost <= 255u; ++cost) {
                    const bof3::u32 cpp = ability_ap_cost(cost, spirit, shaman);
                    const bof3::i32 native =
                        compat_native_ability_get_cost(static_cast<bof3::u8>(cost), acc0, acc1, mode);
                    if (std::cmp_not_equal(cpp, native)) {
                        std::cerr << "Char_AbilityGetCost mismatch cost=" << cost << " acc=(" << bof3::i32(acc0) << ","
                                  << bof3::i32(acc1) << ") mode=" << bof3::i32(mode) << " cpp=" << cpp
                                  << " native=" << native << '\n';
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
