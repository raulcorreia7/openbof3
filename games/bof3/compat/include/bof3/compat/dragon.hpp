#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace bof3::compat {

// Battle_PickGeneFormRow, Battle_PickFusionFormation, Battle_PickFormation,
// Battle_GetAffinityBonus (battle_gene_menu.c) and elemental / heal tables
// (battle_damage_rules.c).

inline constexpr std::uint8_t kGeneFlame = 0u;
inline constexpr std::uint8_t kGeneFrost = 1u;
inline constexpr std::uint8_t kGeneThunder = 2u;
inline constexpr std::uint8_t kGeneShadow = 3u;
inline constexpr std::uint8_t kGeneRadiance = 4u;
inline constexpr std::uint8_t kGeneForce = 5u;
inline constexpr std::uint8_t kGeneDefender = 6u;
inline constexpr std::uint8_t kGeneEldritch = 7u;
inline constexpr std::uint8_t kGeneMiracle = 8u;
inline constexpr std::uint8_t kGeneGross = 9u;
inline constexpr std::uint8_t kGeneThorn = 10u;
inline constexpr std::uint8_t kGeneReverse = 11u;
inline constexpr std::uint8_t kGeneMutant = 12u;
inline constexpr std::uint8_t kGeneUnknown = 13u;
inline constexpr std::uint8_t kGeneTrance = 14u;
inline constexpr std::uint8_t kGeneFailure = 15u;
inline constexpr std::uint8_t kGeneFusion = 16u;
inline constexpr std::uint8_t kGeneInfinity = 17u;
inline constexpr std::uint8_t kGeneEmpty = 0xFFu;

inline constexpr std::uint16_t kElemFire = 1u << 0u;
inline constexpr std::uint16_t kElemFrost = 1u << 1u;
inline constexpr std::uint16_t kElemElectric = 1u << 2u;
inline constexpr std::uint16_t kElemEarth = 1u << 3u;
inline constexpr std::uint16_t kElemWind = 1u << 4u;
inline constexpr std::uint16_t kElemHoly = 1u << 5u;
inline constexpr std::uint16_t kElemPsionic = 1u << 6u;
inline constexpr std::uint16_t kElemStatus = 1u << 7u;
inline constexpr std::uint16_t kElemDeath = 1u << 8u;

struct DragonFormPick {
    std::uint8_t row = 0xFFu;
    std::uint8_t palette = 0u;
};

[[nodiscard]] constexpr bool has_gene(std::span<const std::uint8_t> genes, std::uint8_t gene_id) noexcept {
    for (const std::uint8_t g : genes) {
        if (g == gene_id) return true;
    }
    return false;
}

[[nodiscard]] constexpr DragonFormPick pick_fusion_formation(std::span<const std::uint8_t> genes,
                                                             std::uint8_t ally0_char_id, std::uint8_t ally1_char_id,
                                                             std::uint8_t living_party_count) noexcept {
    if (living_party_count != 3u || !has_gene(genes, kGeneFusion)) return {0u, 0u};
    std::array<std::uint8_t, 2> slots{ally0_char_id, ally1_char_id};
    for (int tries = 0; tries < 2; ++tries) {
        switch (slots[0]) {
        case 1u:
        case 8u:
            if (slots[1] == 2u || slots[1] == 6u) {
                if (has_gene(genes, kGeneEldritch)) return {0x0Cu, 1u};
                return {0x0Bu, 0u};
            }
            break;
        case 2u:
            if (static_cast<std::uint8_t>(slots[1] - 4u) < 2u) return {0u, 0u};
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
        const std::uint8_t tmp = slots[0];
        slots[0] = slots[1];
        slots[1] = tmp;
    }
    return {0xFFu, 0u};
}

[[nodiscard]] constexpr DragonFormPick pick_gene_form_row(std::span<const std::uint8_t> genes,
                                                          std::uint8_t ally0_char_id, std::uint8_t ally1_char_id,
                                                          std::uint8_t living_party_count) noexcept {
    constexpr std::array<std::uint8_t, 11> kCompanionPalette{0u, 7u, 7u, 0u, 0u, 0u, 0u, 0u, 7u, 7u, 0u};
    constexpr std::array<std::array<std::uint8_t, 3>, 11> kRecipes{{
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
    for (std::uint8_t row = 0u; row < 11u; ++row) {
        if (row == 6u) {
            const DragonFormPick hybrid =
                pick_fusion_formation(genes, ally0_char_id, ally1_char_id, living_party_count);
            if (hybrid.row != 0u) return hybrid;
            ++row;
        }
        bool matched = true;
        for (std::uint8_t slot = 0u; slot < 3u; ++slot) {
            const std::uint8_t req = kRecipes[row][slot];
            if (req != kGeneEmpty && !has_gene(genes, req)) {
                matched = false;
                break;
            }
        }
        if (matched) return {row, kCompanionPalette[row]};
    }
    return {0xFFu, 0u};
}

[[nodiscard]] constexpr std::int8_t affinity_bonus(std::int8_t affinity) noexcept {
    constexpr std::array<std::int8_t, 5> kBonuses{-5, -2, 0, 3, 6};
    const int idx = std::clamp(static_cast<int>(affinity) + 2, 0, 4);
    return kBonuses[static_cast<std::size_t>(idx)];
}

[[nodiscard]] constexpr std::int16_t sum_element_damage(const std::array<std::uint8_t, 9>& ranks,
                                                        std::uint16_t element_mask) noexcept {
    constexpr std::array<std::int16_t, 8> kRates{300, 200, 100, 75, 50, 25, 0, -100};
    std::int32_t total = 0;
    for (std::size_t i = 0; i < 5u; ++i) {
        if (element_mask & (1u << i)) {
            const std::uint8_t r = ranks[i] < 8u ? ranks[i] : 2u;
            total += kRates[r];
        }
    }
    return static_cast<std::int16_t>(total);
}

[[nodiscard]] constexpr std::int16_t element_status_hit_rate(const std::array<std::uint8_t, 9>& ranks,
                                                             std::uint16_t element_mask) noexcept {
    constexpr std::array<std::int16_t, 8> kHitRates{-1, 150, 100, 75, 50, 25, 0, 0};
    if ((element_mask & (kElemPsionic | kElemStatus | kElemDeath)) == 0u) return -1;
    std::int32_t value = 0;
    if (element_mask & kElemPsionic) value = kHitRates[ranks[6] < 8u ? ranks[6] : 2u];
    if (element_mask & kElemStatus) value = kHitRates[ranks[7] < 8u ? ranks[7] : 2u];
    if (element_mask & kElemDeath) value = kHitRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<std::int16_t>(value);
}

[[nodiscard]] constexpr std::int16_t element_damage_rate(const std::array<std::uint8_t, 9>& ranks,
                                                         std::uint16_t element_mask) noexcept {
    constexpr std::array<std::int16_t, 8> kDmgRates{300, 200, 100, 75, 50, 25, 0, -100};
    std::int32_t value = 0;
    if (element_mask & kElemPsionic) value = kDmgRates[ranks[6] < 8u ? ranks[6] : 2u];
    if (element_mask & kElemStatus) value = kDmgRates[ranks[7] < 8u ? ranks[7] : 2u];
    if (element_mask & kElemDeath) value = kDmgRates[ranks[8] < 8u ? ranks[8] : 2u];
    return static_cast<std::int16_t>(value);
}

[[nodiscard]] constexpr std::int16_t holy_hit_rate(const std::array<std::uint8_t, 9>& ranks,
                                                   std::uint16_t rule_mask) noexcept {
    constexpr std::array<std::int16_t, 8> kHolyRates{-1, 200, 100, 50, 25, 0, 0, 0};
    if ((rule_mask & kElemHoly) == 0u) return 0;
    return kHolyRates[ranks[5] < 8u ? ranks[5] : 5u];
}

// Battle_CalcHeal (0x800A30E8): returns negative amount to heal, positive amount to harm undead.
[[nodiscard]] constexpr std::int16_t calc_heal(std::uint8_t power, std::uint16_t caster_intl,
                                               std::uint8_t holy_rank) noexcept {
    constexpr std::array<std::int16_t, 8> kHealRates{-300, -200, -100, 0, 50, 100, 200, 400};
    const std::uint32_t rate = static_cast<std::uint32_t>(caster_intl) + 100u;
    const std::int32_t scale = static_cast<std::int32_t>(rate * 100u);
    std::int32_t amount =
        static_cast<std::int32_t>((static_cast<std::uint32_t>(power) * static_cast<std::uint32_t>(scale)) / 100u);
    const std::uint8_t idx = holy_rank < 8u ? holy_rank : 5u;
    amount = (amount * kHealRates[idx]) / 10000;
    return static_cast<std::int16_t>(-amount);
}

// Retail dragon battle sprite mapping (g_BattleDragonArchives -> field_sprites.cpp indices 34..42, 46, 27).
[[nodiscard]] constexpr std::size_t dragon_sprite_slot(std::string_view form_id, std::string_view splice_id) noexcept {
    constexpr std::size_t kNone = ~std::size_t{0};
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
