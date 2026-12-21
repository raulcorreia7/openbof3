#include <bof3/compat/dragon.hpp>
#include <bof3/types.hpp>

#include <array>
#include <iostream>
#include <vector>

#ifdef COMPAT_NATIVE_DRAGON
extern "C" {
bof3::u8 compat_native_pick_gene_form_row(const bof3::u8* genes, bof3::u8 count, bof3::u8 ally0_char_id,
                                          bof3::u8 ally1_char_id, bof3::u8 living_party_count, bof3::u8* out_palette);
bof3::i8 compat_native_get_affinity_bonus(bof3::i8 affinity);
bof3::i16 compat_native_sum_element_damage(bof3::u8 is_enemy, const bof3::u8 ranks[9], bof3::u16 element_mask);
bof3::i16 compat_native_get_element_resistance(bof3::u8 is_enemy, const bof3::u8 ranks[9], bof3::u16 element_mask);
bof3::i16 compat_native_get_element_damage(bof3::u8 is_enemy, const bof3::u8 ranks[9], bof3::u16 element_mask);
bof3::i16 compat_native_get_rule_resistance(bof3::u8 is_enemy, const bof3::u8 ranks[9], bof3::u16 rule_mask);
bof3::i16 compat_native_calc_heal(bof3::u8 is_enemy, bof3::u8 power, bof3::u16 caster_intl, bof3::u8 holy_rank);
}
#endif

namespace {

bool fail(const char* what) {
    std::cerr << what << '\n';
    return false;
}

} // namespace

bof3::i32 run_dragon_compat_test() {
    using namespace bof3::compat;

    // Smoke checks on dragon form picking, affinities, elemental tables, and sprite mapping.
    {
        const std::array<bof3::u8, 3> true_kaiser{kGeneInfinity, kGeneTrance, kGeneRadiance};
        const auto pick = pick_gene_form_row(true_kaiser, 1u, 2u, 3u);
        if (pick.row != 0u || pick.palette != 0u) return fail("True Kaiser row mismatch"), 1;
    }
    {
        const std::array<bof3::u8, 3> trygon{kGeneFlame, kGeneFrost, kGeneThunder};
        const auto pick = pick_gene_form_row(trygon, 1u, 2u, 3u);
        if (pick.row != 1u || pick.palette != 7u) return fail("Trygon row/palette mismatch"), 1;
    }
    {
        const std::array<bof3::u8, 2> hybrid_nina_eldritch{kGeneFusion, kGeneEldritch};
        const auto pick = pick_gene_form_row(hybrid_nina_eldritch, 8u, 2u, 3u);
        if (pick.row != 0x0Cu || pick.palette != 1u) return fail("Hybrid Nina+Garr+Eldritch mismatch"), 1;
    }
    {
        // Garr + Rei with Fusion falls through to row 8 (Myrmidon) when Force+Trance present, or basic otherwise.
        const std::array<bof3::u8, 3> garr_rei{kGeneFusion, kGeneForce, kGeneTrance};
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
    std::vector<std::array<bof3::u8, 3>> combos;
    std::vector<bof3::u8> lengths;
    for (bof3::u8 a = 0; a < 18u; ++a) {
        combos.push_back({a, kGeneEmpty, kGeneEmpty});
        lengths.push_back(1u);
        for (auto b = static_cast<bof3::u8>(a + 1u); b < 18u; ++b) {
            combos.push_back({a, b, kGeneEmpty});
            lengths.push_back(2u);
            for (auto c = static_cast<bof3::u8>(b + 1u); c < 18u; ++c) {
                combos.push_back({a, b, c});
                lengths.push_back(3u);
            }
        }
    }

    constexpr std::array<bof3::u8, 7> kAllies{1u, 2u, 3u, 4u, 5u, 6u, 8u};
    for (bof3::usize idx = 0; idx < combos.size(); ++idx) {
        const std::span<const bof3::u8> set{combos[idx].data(), lengths[idx]};
        // Check solo (living=1) and 2-member (living=2)
        for (bof3::u8 living : {bof3::u8{1u}, bof3::u8{2u}}) {
            bof3::u8 native_pal = 0u;
            const bof3::u8 native_row =
                compat_native_pick_gene_form_row(set.data(), lengths[idx], 1u, 2u, living, &native_pal);
            const auto cpp = pick_gene_form_row(set, 1u, 2u, living);
            if (cpp.row != native_row || cpp.palette != native_pal) {
                std::cerr << "Gene pick mismatch (living=" << bof3::i32(living) << ") cpp=(" << bof3::i32(cpp.row)
                          << "," << bof3::i32(cpp.palette) << ") native=(" << bof3::i32(native_row) << ","
                          << bof3::i32(native_pal) << ")\n";
                return 1;
            }
        }
        // Check all ordered ally pairs when Fusion is in the set (and sample pair otherwise)
        const bool has_fusion = has_gene(set, kGeneFusion);
        for (bof3::u8 a0 : kAllies) {
            for (bof3::u8 a1 : kAllies) {
                if (a0 == a1) continue;
                if (!has_fusion && (a0 != 1u || a1 != 2u)) continue;
                bof3::u8 native_pal = 0u;
                const bof3::u8 native_row =
                    compat_native_pick_gene_form_row(set.data(), lengths[idx], a0, a1, 3u, &native_pal);
                const auto cpp = pick_gene_form_row(set, a0, a1, 3u);
                if (cpp.row != native_row || cpp.palette != native_pal) {
                    std::cerr << "Fusion pick mismatch allies=(" << bof3::i32(a0) << "," << bof3::i32(a1) << ") cpp=("
                              << bof3::i32(cpp.row) << "," << bof3::i32(cpp.palette) << ") native=("
                              << bof3::i32(native_row) << "," << bof3::i32(native_pal) << ")\n";
                    return 1;
                }
            }
        }
    }

    for (bof3::i32 aff = -10; aff <= 10; ++aff) {
        const auto s = static_cast<bof3::i8>(aff);
        if (affinity_bonus(s) != compat_native_get_affinity_bonus(s)) {
            std::cerr << "Affinity bonus mismatch for " << aff << '\n';
            return 1;
        }
    }

    // Exhaustive elemental damage / status / holy / heal checks across player & enemy slots.
    for (bof3::u8 is_enemy = 0; is_enemy < 2u; ++is_enemy) {
        for (bof3::u8 rank = 0; rank < 8u; ++rank) {
            std::array<bof3::u8, 9> ranks{};
            for (bof3::usize i = 0; i < 9u; ++i) ranks[i] = static_cast<bof3::u8>((rank + i) % 8u);
            for (bof3::u16 mask = 0; mask < 32u; ++mask) {
                if (sum_element_damage(ranks, mask) != compat_native_sum_element_damage(is_enemy, ranks.data(), mask)) {
                    std::cerr << "SumElementDamage mismatch rank=" << bof3::i32(rank) << " mask=" << mask << '\n';
                    return 1;
                }
            }
            for (bof3::u16 bits = 0; bits < 8u; ++bits) {
                const auto mask = static_cast<bof3::u16>(bits << 6u);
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
            for (bof3::u16 mask : {bof3::u16{0u}, kElemHoly}) {
                if (holy_hit_rate(ranks, mask) != compat_native_get_rule_resistance(is_enemy, ranks.data(), mask)) {
                    std::cerr << "GetRuleResistance mismatch mask=" << mask << '\n';
                    return 1;
                }
            }
            for (bof3::u8 power : {bof3::u8{10u}, bof3::u8{35u}, bof3::u8{80u}, bof3::u8{200u}}) {
                for (bof3::u16 intl : {bof3::u16{0u}, bof3::u16{24u}, bof3::u16{120u}, bof3::u16{300u}}) {
                    if (calc_heal(power, intl, rank) != compat_native_calc_heal(is_enemy, power, intl, rank)) {
                        std::cerr << "CalcHeal mismatch power=" << bof3::i32(power) << " intl=" << intl
                                  << " rank=" << bof3::i32(rank) << '\n';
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
