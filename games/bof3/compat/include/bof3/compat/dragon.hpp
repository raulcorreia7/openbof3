#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace bof3::compat {

// Battle_PickGeneFormRow, Battle_PickFusionFormation, Battle_PickFormation,
// Battle_GetAffinityBonus (battle_gene_menu.c) and elemental / heal tables
// (battle_damage_rules.c).

inline constexpr u8 kGeneFlame = 0u;
inline constexpr u8 kGeneFrost = 1u;
inline constexpr u8 kGeneThunder = 2u;
inline constexpr u8 kGeneShadow = 3u;
inline constexpr u8 kGeneRadiance = 4u;
inline constexpr u8 kGeneForce = 5u;
inline constexpr u8 kGeneDefender = 6u;
inline constexpr u8 kGeneEldritch = 7u;
inline constexpr u8 kGeneMiracle = 8u;
inline constexpr u8 kGeneGross = 9u;
inline constexpr u8 kGeneThorn = 10u;
inline constexpr u8 kGeneReverse = 11u;
inline constexpr u8 kGeneMutant = 12u;
inline constexpr u8 kGeneUnknown = 13u;
inline constexpr u8 kGeneTrance = 14u;
inline constexpr u8 kGeneFailure = 15u;
inline constexpr u8 kGeneFusion = 16u;
inline constexpr u8 kGeneInfinity = 17u;
inline constexpr u8 kGeneEmpty = 0xFFu;

inline constexpr u16 kElemFire = 1u << 0u;
inline constexpr u16 kElemFrost = 1u << 1u;
inline constexpr u16 kElemElectric = 1u << 2u;
inline constexpr u16 kElemEarth = 1u << 3u;
inline constexpr u16 kElemWind = 1u << 4u;
inline constexpr u16 kElemHoly = 1u << 5u;
inline constexpr u16 kElemPsionic = 1u << 6u;
inline constexpr u16 kElemStatus = 1u << 7u;
inline constexpr u16 kElemDeath = 1u << 8u;

struct DragonFormPick {
    u8 row = 0xFFu;
    u8 palette = 0u;
};

[[nodiscard]] constexpr bool has_gene(std::span<const u8> genes, u8 gene_id) noexcept {
    return std::ranges::contains(genes, gene_id);
}

[[nodiscard]] constexpr DragonFormPick pick_fusion_formation(std::span<const u8> genes, u8 ally0_char_id,
                                                             u8 ally1_char_id, u8 living_party_count) noexcept {
    if (living_party_count != 3u || !has_gene(genes, kGeneFusion)) return {0u, 0u};
    std::array<u8, 2> slots{ally0_char_id, ally1_char_id};
    for (i32 tries = 0; tries < 2; ++tries) {
        switch (slots[0]) {
        case 1u:
        case 8u:
            if (slots[1] == 2u || slots[1] == 6u) {
                if (has_gene(genes, kGeneEldritch)) return {0x0Cu, 1u};
                return {0x0Bu, 0u};
            }
            break;
        case 2u:
            if (static_cast<u8>(slots[1] - 4u) < 2u) return {0u, 0u};
            break;
        case 4u:
            if (slots[1] == 5u || slots[1] == 8u || slots[1] == 1u) {
                if (has_gene(genes, kGeneForce)) return {0x12u, 1u};
                return {0x11u, 0u};
            }
            break;
        case 5u:
            if (slots[1] == 8u || slots[1] == 1u || slots[1] == 6u) {
                if (has_gene(genes, kGeneUnknown)) return {0x14u, 1u};
                return {0x13u, 0u};
            }
            break;
        case 6u:
            if (slots[1] == 2u || slots[1] == 4u) {
                if (has_gene(genes, kGeneShadow)) return {0x0Eu, 1u};
                return {0x0Du, 0u};
            }
            break;
        default:
            break;
        }
        const u8 tmp = slots[0];
        slots[0] = slots[1];
        slots[1] = tmp;
    }
    return {0xFFu, 0u};
}

[[nodiscard]] constexpr DragonFormPick pick_gene_form_row(std::span<const u8> genes, u8 ally0_char_id, u8 ally1_char_id,
                                                          u8 living_party_count) noexcept {
    constexpr std::array<u8, 11> kCompanionPalette{0u, 7u, 7u, 0u, 0u, 0u, 0u, 0u, 7u, 7u, 0u};
    constexpr std::array<std::array<u8, 3>, 11> kRecipes{{
        {0x11u, 0x0Eu, 0x04u},
        {0x00u, 0x01u, 0x02u},
        {0x08u, 0x0Bu, 0x0Au},
        {0x11u, 0x0Fu, 0xFFu},
        {0x11u, 0xFFu, 0xFFu},
        {0x0Fu, 0xFFu, 0xFFu},
        {0x10u, 0xFFu, 0xFFu},
        {0x03u, 0x0Eu, 0xFFu},
        {0x05u, 0x0Eu, 0xFFu},
        {0x08u, 0x0Du, 0xFFu},
        {0x0Cu, 0x0Du, 0xFFu},
    }};
    for (u8 row = 0u; row < 11u; ++row) {
        if (row == 6u) {
            const DragonFormPick hybrid =
                pick_fusion_formation(genes, ally0_char_id, ally1_char_id, living_party_count);
            if (hybrid.row != 0u) return hybrid;
            ++row;
        }
        bool matched = true;
        for (u8 slot = 0u; slot < 3u; ++slot) {
            const u8 req = kRecipes[row][slot];
            if (req != kGeneEmpty && !has_gene(genes, req)) {
                matched = false;
                break;
            }
        }
        if (matched) return {row, kCompanionPalette[row]};
    }
    return {0xFFu, 0u};
}

[[nodiscard]] constexpr i8 affinity_bonus(i8 affinity) noexcept {
    constexpr std::array<i8, 5> kBonuses{-5, -2, 0, 3, 6};
    const i32 idx = std::clamp(static_cast<i32>(affinity) + 2, 0, 4);
    return kBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] constexpr i16 sum_element_damage(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kRates{300, 200, 100, 75, 50, 25, 0, -100};
    i32 total = 0;
    for (usize i = 0; i < 5u; ++i) {
        if (element_mask & (1u << i)) {
            const u8 r = ranks[i] < 8u ? ranks[i] : 2u;
            total += kRates[r];
        }
    }
    return static_cast<i16>(total);
}

[[nodiscard]] constexpr i16 element_status_hit_rate(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kHitRates{-1, 150, 100, 75, 50, 25, 0, 0};
    if ((element_mask & (kElemPsionic | kElemStatus | kElemDeath)) == 0u) return -1;
    i32 value = 0;
    if (element_mask & kElemPsionic) value = kHitRates[ranks[6] < 8u ? ranks[6] : 2u];
    if (element_mask & kElemStatus) value = kHitRates[ranks[7] < 8u ? ranks[7] : 2u];
    if (element_mask & kElemDeath) value = kHitRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 element_damage_rate(const std::array<u8, 9>& ranks, u16 element_mask) noexcept {
    constexpr std::array<i16, 8> kDmgRates{300, 200, 100, 75, 50, 25, 0, -100};
    i32 value = 0;
    if (element_mask & kElemPsionic) value = kDmgRates[ranks[6] < 8u ? ranks[6] : 2u];
    if (element_mask & kElemStatus) value = kDmgRates[ranks[7] < 8u ? ranks[7] : 2u];
    if (element_mask & kElemDeath) value = kDmgRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<i16>(value);
}

[[nodiscard]] constexpr i16 holy_hit_rate(const std::array<u8, 9>& ranks, u16 rule_mask) noexcept {
    constexpr std::array<i16, 8> kHolyRates{-1, 200, 100, 50, 25, 0, 0, 0};
    if ((rule_mask & kElemHoly) == 0u) return 0;
    return kHolyRates[ranks[5] < 8u ? ranks[5] : 5u];
}

// Battle_CalcHeal (0x800A30E8): returns negative amount to heal, positive amount to harm undead.
[[nodiscard]] constexpr i16 calc_heal(u8 power, u16 caster_intl, u8 holy_rank) noexcept {
    constexpr std::array<i16, 8> kHealRates{-300, -200, -100, 0, 50, 100, 200, 400};
    const u32 rate = static_cast<u32>(caster_intl) + 100u;
    const auto scale = static_cast<i32>(rate * 100u);
    auto amount = static_cast<i32>((static_cast<u32>(power) * static_cast<u32>(scale)) / 100u);
    const u8 idx = holy_rank < 8u ? holy_rank : 5u;
    amount = (amount * kHealRates[idx]) / 10000;
    return static_cast<i16>(-amount);
}

// Retail dragon battle sprite mapping (g_BattleDragonArchives -> field_sprites.cpp indices 34..42, 46, 27).
[[nodiscard]] constexpr usize dragon_sprite_slot(std::string_view form_id, std::string_view splice_id) noexcept {
    constexpr usize kNone = ~usize{0};
    const std::string_view key = !splice_id.empty() ? splice_id : form_id;
    if (key == "whelp" || key == "whelp_failure" || key == "wildfire" || key == "flame_whelp" || key == "frost_whelp" ||
        key == "thunder_whelp" || key == "radiance_whelp" || key == "shadow_whelp")
        return 46u;                                         // PAPYD00
    if (key == "dragon" || key == "trygon") return 34u;     // DRG00
    if (key == "pygmy") return 35u;                         // DRG01
    if (key == "hybrid_6" || key == "hybrid_7") return 36u; // DRG02 (Rei+Momo/Nina)
    if (key == "hybrid_0" || key == "hybrid_1") return 37u; // DRG03 (Nina+Garr/Peco)
    if (key == "tiamat") return 38u;                        // DRG04
    if (key == "hybrid_2" || key == "hybrid_3") return 39u; // DRG05 (Peco+Garr/Rei)
    if (key == "behemoth" || key == "mammoth") return 40u;  // DRG06
    if (key == "warrior" || key == "myrmidon") return 41u;  // DRG07
    if (key == "hybrid_8" || key == "hybrid_9") return 42u; // DRG08 (Momo+Nina/Peco)
    if (key == "kaiser_controlled" || key == "kaiser_berserk" || key == "kaiser_failure" || key == "kaiser")
        return 53u;                     // Kaiser Dragon sprite (bin/bmagic/kaizar_d.emi)
    if (key == "weretiger") return 54u; // Rei Weretiger sprite (bin/bplchar/rtd00.emi)
    if (key == "hybrid") return 37u;
    return kNone;
}

} // namespace bof3::compat
