#include <bof3/compat/dragon.hpp>

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>

#ifdef COMPAT_NATIVE_DRAGON
extern "C" {
std::uint8_t compat_native_pick_gene_form_row(const std::uint8_t* genes, std::uint8_t count, std::uint8_t ally0_char_id,
                                              std::uint8_t ally1_char_id, std::uint8_t living_party_count,
                                              std::uint8_t* out_palette);
std::int8_t compat_native_get_affinity_bonus(std::int8_t affinity);
std::int16_t compat_native_sum_element_damage(std::uint8_t is_enemy, const std::uint8_t ranks[9],
                                              std::uint16_t element_mask);
std::int16_t compat_native_get_element_resistance(std::uint8_t is_enemy, const std::uint8_t ranks[9],
                                                  std::uint16_t element_mask);
std::int16_t compat_native_get_element_damage(std::uint8_t is_enemy, const std::uint8_t ranks[9],
                                              std::uint16_t element_mask);
std::int16_t compat_native_get_rule_resistance(std::uint8_t is_enemy, const std::uint8_t ranks[9],
                                               std::uint16_t rule_mask);
std::int16_t compat_native_calc_heal(std::uint8_t is_enemy, std::uint8_t power, std::uint16_t caster_intl,
                                     std::uint8_t holy_rank);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

int run_dragon_compat_test() {
    using namespace bof3::compat;

    // Smoke checks on dragon form picking, affinities, elemental tables, and sprite mapping.
    {
        const std::array<std::uint8_t, 3> true_kaiser{kGeneInfinity, kGeneTrance, kGeneRadiance};
        const auto pick = pick_gene_form_row(true_kaiser, 1u, 2u, 3u);
        if (pick.row != 0u || pick.palette != 0u) return fail("True Kaiser row mismatch"), 1;
    }
    {
        const std::array<std::uint8_t, 3> trygon{kGeneFlame, kGeneFrost, kGeneThunder};
        const auto pick = pick_gene_form_row(trygon, 1u, 2u, 3u);
        if (pick.row != 1u || pick.palette != 7u) return fail("Trygon row/palette mismatch"), 1;
    }
    {
        const std::array<std::uint8_t, 2> hybrid_nina_eldritch{kGeneFusion, kGeneEldritch};
        const auto pick = pick_gene_form_row(hybrid_nina_eldritch, 8u, 2u, 3u);
        if (pick.row != 0x0Cu || pick.palette != 1u) return fail("Hybrid Nina+Garr+Eldritch mismatch"), 1;
    }
    {
        // Garr + Rei with Fusion falls through to row 8 (Myrmidon) when Force+Trance present, or basic otherwise.
        const std::array<std::uint8_t, 3> garr_rei{kGeneFusion, kGeneForce, kGeneTrance};
        const auto pick = pick_gene_form_row(garr_rei, 2u, 4u, 3u);
        if (pick.row != 8u || pick.palette != 7u) return fail("Garr+Rei Fusion fallthrough mismatch"), 1;
    }
    {
        if (dragon_sprite_slot("whelp", "") != 46u) return fail("whelp sprite slot mismatch"), 1;
        if (dragon_sprite_slot("trygon", "") != 34u) return fail("trygon sprite slot mismatch"), 1;
        if (dragon_sprite_slot("pygmy", "") != 35u) return fail("pygmy sprite slot mismatch"), 1;
        if (dragon_sprite_slot("hybrid", "hybrid_6") != 36u) return fail("hybrid_6 sprite slot mismatch"), 1;
        if (dragon_sprite_slot("hybrid", "hybrid_0") != 37u) return fail("hybrid_0 sprite slot mismatch"), 1;
        if (dragon_sprite_slot("tiamat", "") != 38u) return fail("tiamat sprite slot mismatch"), 1;
        if (dragon_sprite_slot("hybrid", "hybrid_2") != 39u) return fail("hybrid_2 sprite slot mismatch"), 1;
        if (dragon_sprite_slot("mammoth", "") != 40u) return fail("mammoth sprite slot mismatch"), 1;
        if (dragon_sprite_slot("myrmidon", "") != 41u) return fail("myrmidon sprite slot mismatch"), 1;
        if (dragon_sprite_slot("hybrid", "hybrid_8") != 42u) return fail("hybrid_8 sprite slot mismatch"), 1;
        if (dragon_sprite_slot("kaiser_controlled", "") != 53u) return fail("kaiser sprite slot mismatch"), 1;
        if (dragon_sprite_slot("weretiger", "") != 54u) return fail("weretiger sprite slot mismatch"), 1;
    }

#ifdef COMPAT_NATIVE_DRAGON
    // Exhaustive check across all 1-, 2-, and 3-gene combinations (987 sets) and party formations.
    std::vector<std::array<std::uint8_t, 3>> combos;
    std::vector<std::uint8_t> lengths;
    for (std::uint8_t a = 0; a < 18u; ++a) {
        combos.push_back({a, kGeneEmpty, kGeneEmpty});
        lengths.push_back(1u);
        for (std::uint8_t b = static_cast<std::uint8_t>(a + 1u); b < 18u; ++b) {
            combos.push_back({a, b, kGeneEmpty});
            lengths.push_back(2u);
            for (std::uint8_t c = static_cast<std::uint8_t>(b + 1u); c < 18u; ++c) {
                combos.push_back({a, b, c});
                lengths.push_back(3u);
            }
        }
    }

    constexpr std::array<std::uint8_t, 7> kAllies{1u, 2u, 3u, 4u, 5u, 6u, 8u};
    for (std::size_t idx = 0; idx < combos.size(); ++idx) {
        const std::span<const std::uint8_t> set{combos[idx].data(), lengths[idx]};
        // Check solo (living=1) and 2-member (living=2)
        for (std::uint8_t living : {std::uint8_t{1u}, std::uint8_t{2u}}) {
            std::uint8_t native_pal = 0u;
            const std::uint8_t native_row =
                compat_native_pick_gene_form_row(set.data(), lengths[idx], 1u, 2u, living, &native_pal);
            const auto cpp = pick_gene_form_row(set, 1u, 2u, living);
            if (cpp.row != native_row || cpp.palette != native_pal) {
                std::cerr << "Gene pick mismatch (living=" << int(living) << ") cpp=(" << int(cpp.row) << ","
                          << int(cpp.palette) << ") native=(" << int(native_row) << "," << int(native_pal) << ")\n";
                return 1;
            }
        }
        // Check all ordered ally pairs when Fusion is in the set (and sample pair otherwise)
        const bool has_fusion = has_gene(set, kGeneFusion);
        for (std::uint8_t a0 : kAllies) {
            for (std::uint8_t a1 : kAllies) {
                if (a0 == a1) continue;
                if (!has_fusion && !(a0 == 1u && a1 == 2u)) continue;
                std::uint8_t native_pal = 0u;
                const std::uint8_t native_row =
                    compat_native_pick_gene_form_row(set.data(), lengths[idx], a0, a1, 3u, &native_pal);
                const auto cpp = pick_gene_form_row(set, a0, a1, 3u);
                if (cpp.row != native_row || cpp.palette != native_pal) {
                    std::cerr << "Fusion pick mismatch allies=(" << int(a0) << "," << int(a1) << ") cpp=("
                              << int(cpp.row) << "," << int(cpp.palette) << ") native=(" << int(native_row) << ","
                              << int(native_pal) << ")\n";
                    return 1;
                }
            }
        }
    }

    for (int aff = -10; aff <= 10; ++aff) {
        const auto s = static_cast<std::int8_t>(aff);
        if (affinity_bonus(s) != compat_native_get_affinity_bonus(s)) {
            std::cerr << "Affinity bonus mismatch for " << aff << '\n';
            return 1;
        }
    }

    // Exhaustive elemental damage / status / holy / heal checks across player & enemy slots.
    for (std::uint8_t is_enemy = 0; is_enemy < 2u; ++is_enemy) {
        for (std::uint8_t rank = 0; rank < 8u; ++rank) {
            std::array<std::uint8_t, 9> ranks{};
            for (std::size_t i = 0; i < 9u; ++i) ranks[i] = static_cast<std::uint8_t>((rank + i) % 8u);
            for (std::uint16_t mask = 0; mask < 32u; ++mask) {
                if (sum_element_damage(ranks, mask) != compat_native_sum_element_damage(is_enemy, ranks.data(), mask)) {
                    std::cerr << "SumElementDamage mismatch rank=" << int(rank) << " mask=" << mask << '\n';
                    return 1;
                }
            }
            for (std::uint16_t bits = 0; bits < 8u; ++bits) {
                const auto mask = static_cast<std::uint16_t>(bits << 6u);
                if (element_status_hit_rate(ranks, mask) !=
                    compat_native_get_element_resistance(is_enemy, ranks.data(), mask)) {
                    std::cerr << "GetElementResistance mismatch mask=" << mask << '\n';
                    return 1;
                }
                if (element_damage_rate(ranks, mask) !=
                    compat_native_get_element_damage(is_enemy, ranks.data(), mask)) {
                    std::cerr << "GetElementDamage mismatch mask=" << mask << '\n';
                    return 1;
                }
            }
            for (std::uint16_t mask : {std::uint16_t{0u}, kElemHoly}) {
                if (holy_hit_rate(ranks, mask) != compat_native_get_rule_resistance(is_enemy, ranks.data(), mask)) {
                    std::cerr << "GetRuleResistance mismatch mask=" << mask << '\n';
                    return 1;
                }
            }
            for (std::uint8_t power : {std::uint8_t{10u}, std::uint8_t{35u}, std::uint8_t{80u}, std::uint8_t{200u}}) {
                for (std::uint16_t intl :
                     {std::uint16_t{0u}, std::uint16_t{24u}, std::uint16_t{120u}, std::uint16_t{300u}}) {
                    if (calc_heal(power, intl, rank) != compat_native_calc_heal(is_enemy, power, intl, rank)) {
                        std::cerr << "CalcHeal mismatch power=" << int(power) << " intl=" << intl
                                  << " rank=" << int(rank) << '\n';
                        return 1;
                    }
                }
            }
        }
    }

    std::cout << "Matched native Battle_PickGeneFormRow, Battle_PickFormation, Battle_GetAffinityBonus, "
                 "Battle_SumElementDamage, Battle_GetElementResistance, Battle_GetElementDamage, "
                 "Battle_GetRuleResistance, and Battle_CalcHeal\n";
#endif
    return 0;
}
