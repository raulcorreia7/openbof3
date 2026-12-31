#include <bof3/sim/rules/progression_rules.hpp>

#include <algorithm>
#include <limits>

namespace bof3::sim_rules {
namespace {

constexpr u32 kShopPercentFull = 100u;
constexpr u32 kShopPercentCoupons = 80u;
constexpr u32 kShopPercentFlier = 70u;
constexpr u32 kAntiqueFirstItem = 43u;
constexpr u32 kAntiqueItemCount = 12u;
constexpr i64 kAntiqueMultiplier = 50;
constexpr usize kClassicDragonAbilityLimit = 10u;

constexpr std::array<u8, kDragonRecipeCount> kDragonFormPalettes{{
    0u,
    7u,
    7u,
    0u,
    0u,
    0u,
    0u,
    0u,
    7u,
    7u,
    0u,
}};

constexpr std::array<std::array<u8, 3u>, kDragonRecipeCount> kDragonFormRecipes{{
    {{kGeneInfinity, kGeneTrance, kGeneRadiance}},
    {{kGeneFlame, kGeneFrost, kGeneThunder}},
    {{kGeneMiracle, kGeneReverse, kGeneThorn}},
    {{kGeneInfinity, kGeneFailure, kDragonGeneWildcard}},
    {{kGeneInfinity, kDragonGeneWildcard, kDragonGeneWildcard}},
    {{kGeneFailure, kDragonGeneWildcard, kDragonGeneWildcard}},
    {{kGeneFusion, kDragonGeneWildcard, kDragonGeneWildcard}},
    {{kGeneShadow, kGeneTrance, kDragonGeneWildcard}},
    {{kGeneForce, kGeneTrance, kDragonGeneWildcard}},
    {{kGeneMiracle, kGeneUnknown, kDragonGeneWildcard}},
    {{kGeneMutant, kGeneUnknown, kDragonGeneWildcard}},
}};

constexpr std::array<std::array<i8, kDragonAffinityCount>, kDragonGeneCount> kGeneAffinityRows{{
    {{1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {{-1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {{0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {{0, 0, 0, 1, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {{0, 0, 0, -1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {{0, 0, 0, 0, 0, -1, 1, 0, 1, 0, 1, 1, 0, 0}},
    {{0, 0, 0, 0, 0, 1, 0, 1, -1, 0, 1, 0, 1, 0}},
    {{0, 0, 0, 0, 0, 0, -1, 0, 0, 1, 1, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 1, 1, 1, -1, 0, 0, 0, 0, 1}},
    {{0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0}},
    {{2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2}},
    {{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
}};

constexpr std::array<std::array<u8, 5u>, kDragonBaseFormCount> kDragonBaseMultipliers{{
    {{12u, 13u, 12u, 12u, 10u}},
    {{18u, 15u, 15u, 12u, 10u}},
    {{15u, 20u, 12u, 15u, 10u}},
    {{30u, 20u, 20u, 8u, 10u}},
}};

constexpr std::array<i8, 5u> kGeneAffinityStatBonuses{{-5, -2, 0, 3, 6}};

constexpr std::array<std::array<u8, 5u>, 3u> kAffinityLevelResistance{{
    {{0u, 1u, 2u, 6u, 7u}},
    {{2u, 2u, 2u, 5u, 6u}},
    {{4u, 4u, 5u, 6u, 7u}},
}};

constexpr std::array<std::array<u8, 3u>, kDragonBaseFormCount> kDragonBaseAbilities{{
    {{0x78u, 0x08u, 0x00u}},
    {{0x79u, 0x0Du, 0x00u}},
    {{0x02u, 0x13u, 0x00u}},
    {{0xE2u, 0x0Cu, 0x0Fu}},
}};

constexpr std::array<std::array<u8, 3u>, 15u> kDragonComboAbilities{{
    {{0x7Au, 0x85u, 0x00u}},
    {{0x7Bu, 0x86u, 0x00u}},
    {{0x7Cu, 0x87u, 0x00u}},
    {{0x7Eu, 0x09u, 0x00u}},
    {{0x7Du, 0x88u, 0x00u}},
    {{0x5Du, 0x00u, 0x00u}},
    {{0x60u, 0x00u, 0x00u}},
    {{0x63u, 0x00u, 0x00u}},
    {{0x6Au, 0x00u, 0x00u}},
    {{0x4Du, 0x00u, 0x00u}},
    {{0x00u, 0x00u, 0x00u}},
    {{0x27u, 0x00u, 0x00u}},
    {{0x1Au, 0x00u, 0x00u}},
    {{0x73u, 0x48u, 0x49u}},
    {{0x37u, 0x00u, 0x00u}},
}};

struct SpecialFormRow {
    std::array<u8, 5u> mults{};
    std::array<u8, kResistanceSlotCount> res{};
};

constexpr std::array<SpecialFormRow, kDragonSpecialFormCount> kDragonSpecialFormStats{{
    {{{30u, 25u, 25u, 15u, 15u}}, {{5u, 5u, 5u, 5u, 5u, 5u, 6u, 6u, 6u}}},
    {{{22u, 18u, 18u, 12u, 10u}}, {{6u, 6u, 6u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{1u, 25u, 30u, 20u, 10u}}, {{6u, 6u, 6u, 6u, 6u, 3u, 6u, 6u, 6u}}},
    {{{12u, 13u, 12u, 12u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{30u, 25u, 25u, 15u, 15u}}, {{5u, 5u, 5u, 5u, 5u, 5u, 6u, 6u, 6u}}},
    {{{10u, 10u, 10u, 10u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{1u, 1u, 1u, 1u, 1u}}, {{1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u}}},
    {{{25u, 18u, 18u, 10u, 15u}}, {{2u, 2u, 2u, 6u, 2u, 3u, 6u, 6u, 6u}}},
    {{{18u, 30u, 12u, 15u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{100u, 20u, 0u, 5u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{10u, 1u, 1u, 30u, 30u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{12u, 12u, 10u, 15u, 25u}}, {{2u, 2u, 2u, 2u, 6u, 5u, 2u, 2u, 2u}}},
    {{{12u, 12u, 10u, 15u, 30u}}, {{2u, 2u, 2u, 2u, 6u, 5u, 2u, 2u, 2u}}},
    {{{25u, 15u, 15u, 8u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{25u, 15u, 15u, 8u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{20u, 18u, 18u, 8u, 10u}}, {{6u, 1u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{25u, 20u, 20u, 8u, 10u}}, {{7u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{15u, 15u, 12u, 20u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{15u, 15u, 12u, 20u, 10u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{15u, 15u, 12u, 10u, 25u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
    {{{15u, 15u, 12u, 10u, 30u}}, {{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u}}},
}};

constexpr std::array<std::array<u8, 8u>, kDragonSpecialFormCount> kDragonSpecialFormAbilities{{
    {{0x83u, 0x15u, 0x36u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x7Au, 0x7Bu, 0x7Cu, 0x79u, 0x0Du, 0x00u, 0x00u, 0x00u}},
    {{0x78u, 0x0Fu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x83u, 0x15u, 0x36u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x83u, 0x36u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x78u, 0x08u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x84u, 0x7Eu, 0x33u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x02u, 0x13u, 0x05u, 0x04u, 0x31u, 0x1Du, 0x9Cu, 0xDAu}},
    {{0x12u, 0xE3u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x79u, 0x0Du, 0xDBu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x65u, 0x62u, 0x5Du, 0x60u, 0xE1u, 0x00u, 0x00u, 0x00u}},
    {{0x65u, 0x62u, 0x5Du, 0x60u, 0x68u, 0x63u, 0xE1u, 0x00u}},
    {{0x30u, 0x33u, 0x79u, 0xDCu, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x30u, 0x33u, 0x79u, 0xDDu, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x7Au, 0x85u, 0x5Du, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x7Au, 0x85u, 0x5Du, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0xABu, 0x79u, 0xDFu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0xABu, 0x79u, 0xE0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u}},
    {{0x54u, 0x52u, 0x55u, 0x48u, 0x73u, 0xDEu, 0x00u, 0x00u}},
    {{0x54u, 0x52u, 0x55u, 0x48u, 0x73u, 0x49u, 0x6Eu, 0xDEu}},
}};

[[nodiscard]] constexpr i64 SatAdd(i64 a, i64 b) noexcept {
    if (b > 0 && a > std::numeric_limits<i64>::max() - b) return std::numeric_limits<i64>::max();
    if (b < 0 && a < std::numeric_limits<i64>::min() - b) return std::numeric_limits<i64>::min();
    return a + b;
}

[[nodiscard]] constexpr i64 SatMul(i64 a, i64 b) noexcept {
    if (a == 0 || b == 0) return 0;
    const __int128 prod = static_cast<__int128>(a) * static_cast<__int128>(b);
    if (prod > std::numeric_limits<i64>::max()) return std::numeric_limits<i64>::max();
    if (prod < std::numeric_limits<i64>::min()) return std::numeric_limits<i64>::min();
    return static_cast<i64>(prod);
}

[[nodiscard]] bool HasGene(Span<const u8> genes, u8 target) noexcept {
    return std::ranges::contains(genes, target);
}

[[nodiscard]] u8 PickFusionFormation(Span<const u8> genes, Span<const u8> allies, u32 living_party_count,
                                     u8& out_palette) noexcept {
    if (living_party_count != 3u || !HasGene(genes, kGeneFusion) || allies.size() < 2u) return 0u;
    std::array<u8, 2u> slots{allies[0u], allies[1u]};
    for (u8 tries = 0u; tries < 2u; ++tries) {
        switch (slots[0u]) {
        case 1u:
        case 8u:
            if (slots[1u] == 2u || slots[1u] == 6u) {
                if (HasGene(genes, kGeneEldritch)) {
                    out_palette = 1u;
                    return 0x0Cu;
                }
                return 0x0Bu;
            }
            break;
        case 2u:
            if (static_cast<u8>(slots[1u] - 4u) < 2u) return 0u;
            break;
        case 4u:
            if (slots[1u] == 5u || slots[1u] == 8u || slots[1u] == 1u) {
                if (HasGene(genes, kGeneForce)) {
                    out_palette = 1u;
                    return 0x12u;
                }
                return 0x11u;
            }
            break;
        case 5u:
            if (slots[1u] == 8u || slots[1u] == 1u || slots[1u] == 6u) {
                if (HasGene(genes, kGeneUnknown)) {
                    out_palette = 1u;
                    return 0x14u;
                }
                return 0x13u;
            }
            break;
        case 6u:
            if (slots[1u] == 2u || slots[1u] == 4u) {
                if (HasGene(genes, kGeneShadow)) {
                    out_palette = 1u;
                    return 0x0Eu;
                }
                return 0x0Du;
            }
            break;
        default:
            break;
        }
        std::swap(slots[0u], slots[1u]);
    }
    return kDragonGeneWildcard;
}

[[nodiscard]] u8 PickGeneFormRow(Span<const u8> genes, Span<const u8> allies, u32 living_party_count,
                                 u8& out_palette) noexcept {
    for (u8 row = 0u; row < kDragonRecipeCount; ++row) {
        if (row == 6u) {
            const u8 pick = PickFusionFormation(genes, allies, living_party_count, out_palette);
            if (pick != 0u) return pick;
            ++row;
        }
        bool matched = true;
        for (u8 slot = 0u; slot < 3u; ++slot) {
            const u8 req_gene = kDragonFormRecipes[row][slot];
            if (req_gene == kDragonGeneWildcard) continue;
            if (!HasGene(genes, req_gene)) {
                matched = false;
                break;
            }
        }
        if (matched) {
            out_palette = kDragonFormPalettes[row];
            return row;
        }
    }
    return kDragonGeneWildcard;
}

void AppendUniqueCombo(u8 combo_idx, std::vector<u32>& out, bool enforce_classic_cap) {
    if (combo_idx >= kDragonComboAbilities.size()) return;
    for (const u8 ab : kDragonComboAbilities[combo_idx]) {
        if (ab == 0u) return;
        if (std::ranges::contains(out, static_cast<u32>(ab))) continue;
        if (enforce_classic_cap && out.size() >= kClassicDragonAbilityLimit - 1u) return;
        out.push_back(ab);
    }
}

[[nodiscard]] i8 AffinityBonus(i8 aff) noexcept {
    const i32 idx = std::clamp<i32>(static_cast<i32>(aff) + 2, 0, 4);
    return kGeneAffinityStatBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] u8 AffinityResistance(usize group, i8 aff) noexcept {
    const i32 idx = std::clamp<i32>(static_cast<i32>(aff) + 2, 0, 4);
    return kAffinityLevelResistance[group][static_cast<usize>(idx)];
}

[[nodiscard]] i64 ApplyLevelStatGain(i64 current, i64 base_gain, i64 master_mod, i64 cap,
                                     const RuleLimits& limits) noexcept {
    const i64 gain = std::max<i64>(0, base_gain + master_mod);
    if (limits.IsClassic()) {
        const u32 sum = static_cast<u32>(std::max<i64>(0, current)) + static_cast<u32>(gain);
        const u16 sat = sum > 65535u ? 65535u : static_cast<u16>(sum);
        const i64 fallback = RuleLimits::Classic1to1().max_stat;
        const u16 eff_cap = static_cast<u16>(std::min<i64>(cap > 0 ? cap : fallback, 65535));
        return sat > eff_cap ? eff_cap : sat;
    }
    i64 sum = SatAdd(current, gain);
    if (cap > 0 && sum > cap) sum = cap;
    return sum;
}

} // namespace

i64 ComputeExpShare(i64 total_exp, u32 eligible_recipients) noexcept {
    if (total_exp <= 0 || eligible_recipients == 0u) return 0;
    const i64 count = static_cast<i64>(eligible_recipients);
    return SatAdd(total_exp, count - 1) / count;
}

i64 ApplyExpGain(i64 current_exp, i64 gain, const RuleLimits& limits) noexcept {
    const i64 sum = SatAdd(current_exp, std::max<i64>(0, gain));
    if (limits.IsClassic()) {
        const i64 cap = limits.max_exp > 0 ? limits.max_exp : RuleLimits::Classic1to1().max_exp;
        return std::min<i64>(sum, cap);
    }
    if (limits.max_exp > 0) return std::min<i64>(sum, limits.max_exp);
    return sum;
}

i64 ComputeBattleZenny(i64 base_zenny, bool has_midas_stone) noexcept {
    if (base_zenny <= 0) return 0;
    if (!has_midas_stone) return base_zenny;
    return SatAdd(base_zenny, base_zenny >> 1);
}

ZennyUpdateResult ApplyZennyAdd(i64 current_zenny, i64 amount, const RuleLimits& limits) noexcept {
    const i64 sum = SatAdd(current_zenny, amount);
    if (limits.IsClassic()) {
        const i64 cap = limits.max_zenny > 0 ? limits.max_zenny : RuleLimits::Classic1to1().max_zenny;
        if (sum > cap) return {.zenny = cap, .succeeded = false, .clamped = true};
        return {.zenny = std::max<i64>(0, sum), .succeeded = true, .clamped = false};
    }
    if (limits.max_zenny > 0 && sum > limits.max_zenny) {
        return {.zenny = limits.max_zenny, .succeeded = false, .clamped = true};
    }
    return {.zenny = std::max<i64>(0, sum), .succeeded = true, .clamped = false};
}

ZennyUpdateResult TrySpendZenny(i64 current_zenny, i64 amount) noexcept {
    if (amount < 0 || current_zenny < amount) {
        return {.zenny = current_zenny, .succeeded = false, .clamped = false};
    }
    return {.zenny = current_zenny - amount, .succeeded = true, .clamped = false};
}

i64 ComputeTargetLevel(i64 total_exp, Span<const LevelGrowthEntry> growth_table, const RuleLimits& limits) noexcept {
    const i64 limit = (limits.max_level > 0) ? std::min<i64>(limits.max_level, static_cast<i64>(growth_table.size()))
                                             : static_cast<i64>(growth_table.size());
    i64 cumulative = 0;
    i64 new_level = 1;
    while (new_level < limit) {
        cumulative = SatAdd(cumulative, growth_table[static_cast<usize>(new_level)].exp_to_next);
        if (total_exp < cumulative) break;
        ++new_level;
    }
    return new_level;
}

LevelUpOutcome ApplyCharacterLevelUps(const CharacterProgressionState& state, Span<const LevelGrowthEntry> growth_table,
                                      const RuleLimits& limits) {
    LevelUpOutcome out{};
    out.updated = state;
    if (growth_table.empty()) return out;

    const i64 max_lv = (limits.max_level > 0) ? std::min<i64>(limits.max_level, static_cast<i64>(growth_table.size()))
                                              : static_cast<i64>(growth_table.size());
    if (state.level >= max_lv) return out;

    const i64 new_level = ComputeTargetLevel(state.exp, growth_table, limits);
    if (new_level <= state.level) return out;

    for (i64 lv = state.level; lv < new_level; ++lv) {
        const LevelGrowthEntry& row = growth_table[static_cast<usize>(lv)];
        out.updated.base_max_hp =
            ApplyLevelStatGain(out.updated.base_max_hp, row.hp, state.master_mods.hp, limits.max_hp, limits);
        out.updated.base_max_ap =
            ApplyLevelStatGain(out.updated.base_max_ap, row.ap, state.master_mods.ap, limits.max_ap, limits);
        out.updated.base_power =
            ApplyLevelStatGain(out.updated.base_power, row.power, state.master_mods.power, limits.max_stat, limits);
        out.updated.base_defense = ApplyLevelStatGain(out.updated.base_defense, row.defense, state.master_mods.defense,
                                                      limits.max_stat, limits);
        out.updated.base_agility = ApplyLevelStatGain(out.updated.base_agility, row.agility, state.master_mods.agility,
                                                      limits.max_stat, limits);
        out.updated.base_intelligence = ApplyLevelStatGain(out.updated.base_intelligence, row.intelligence,
                                                           state.master_mods.intelligence, limits.max_stat, limits);
        if (row.ability != 0u) out.learned_abilities.push_back(row.ability);
        if (row.extra_ability != 0u) out.learned_abilities.push_back(row.extra_ability);
    }

    out.updated.level = new_level;
    out.levels_gained = new_level - state.level;
    return out;
}

i64 ComputeDragonGeneApCost(Span<const u8> genes) noexcept {
    i64 total = 0;
    for (const u8 g : genes) {
        if (g < kDragonGeneApCosts.size()) total += kDragonGeneApCosts[g];
    }
    return total;
}

i64 ComputeDragonApUpkeep(i64 total_gene_ap_cost) noexcept {
    if (total_gene_ap_cost <= 0) return 0;
    return (total_gene_ap_cost + 1) >> 1;
}

DragonSpliceResult ResolveDragonSplice(const DragonSpliceRequest& req, DeterministicRng& rng,
                                       const RuleLimits& limits) {
    DragonSpliceResult out{};
    out.initial_ap_cost = ComputeDragonGeneApCost(req.genes);
    out.per_round_ap_upkeep = ComputeDragonApUpkeep(out.initial_ap_cost);

    u8 palette = 0u;
    const u8 special_slot = PickGeneFormRow(req.genes, req.ally_character_ids, req.living_party_count, palette);
    if (special_slot != kDragonGeneWildcard && special_slot < kDragonSpecialFormCount) {
        out.is_special_form = true;
        out.form_id = static_cast<u8>(special_slot + 4u);
        out.palette_id = palette;
        out.berserk_kaiser = out.form_id == kDragonFormBerserkKaiser;
        out.controlled_kaiser = out.form_id == kDragonFormFailureKaiser || out.form_id == kDragonFormTrueKaiser;

        const SpecialFormRow& row = kDragonSpecialFormStats[special_slot];
        const i64 raw_hp = ScalePercentValue(req.base_max_hp, static_cast<i64>(row.mults[0u]) * 10, limits);
        out.max_hp = raw_hp - ((SatMul(raw_hp, req.fatigue) + 5) / 10);
        out.power = ScaleStatValue(req.base_power, static_cast<i64>(row.mults[1u]) * 10, limits);
        out.defense = ScaleStatValue(req.base_defense, static_cast<i64>(row.mults[2u]) * 10, limits);
        out.agility = ScaleStatValue(req.base_agility, static_cast<i64>(row.mults[3u]) * 10, limits);
        out.intelligence = ScaleStatValue(req.base_intelligence, static_cast<i64>(row.mults[4u]) * 10, limits);
        out.resistances = row.res;

        for (const u8 ab : kDragonSpecialFormAbilities[special_slot]) {
            if (ab == 0u) break;
            out.abilities.push_back(ab);
        }
        out.abilities.push_back(kAbilityRestoreForm);
        return out;
    }

    // Standard affinity-based form resolution (Whelp=0, Dragon=1, Warrior=2, Behemoth=3).
    std::array<i8, kDragonAffinityCount> aff{};
    for (const u8 g : req.genes) {
        if (g == kGeneThorn || g == kGeneReverse || g == kGeneMutant || g >= kDragonGeneCount) continue;
        for (usize j = 0u; j < kDragonAffinityCount; ++j) {
            aff[j] = static_cast<i8>(aff[j] + kGeneAffinityRows[g][j]);
        }
    }
    for (const u8 g : req.genes) {
        if (g == kGeneReverse) {
            for (usize j = 0u; j < 10u; ++j) aff[j] = static_cast<i8>(-aff[j]);
        }
    }
    for (const u8 g : req.genes) {
        if (g == kGeneThorn) {
            for (usize j = 0u; j < kDragonAffinityCount; ++j) aff[j] = static_cast<i8>(aff[j] * 2);
        }
    }
    for (const u8 g : req.genes) {
        if (g == kGeneMutant) {
            for (usize j = 0u; j < kDragonAffinityCount; ++j) {
                if (aff[j] == 0) {
                    if (rng.Mod(10) == 0) {
                        aff[j] = static_cast<i8>(aff[j] + (rng.Mask(1) != 0 ? 1 : -1));
                    }
                } else if (rng.Mask(1) != 0) {
                    aff[j] = static_cast<i8>(aff[j] + (rng.Mask(1) != 0 ? 1 : -1));
                }
            }
        }
    }

    u8 base_form = 0u;
    if (aff[13u] > 0)
        base_form = 3u; // Behemoth
    else if (aff[11u] > 0)
        base_form = 2u; // Warrior
    else if (aff[10u] >= 2)
        base_form = 1u; // Dragon
    out.form_id = base_form;

    const auto scale_base_stat = [&](i64 base, usize mult_idx, usize aff_idx, bool is_hp) -> i64 {
        const i64 pct = static_cast<i64>(kDragonBaseMultipliers[base_form][mult_idx]) + AffinityBonus(aff[aff_idx]);
        if (is_hp) {
            const i64 raw = pct > 0 ? ScalePercentValue(base, pct * 10, limits) : 1;
            return raw - ((SatMul(raw, req.fatigue) + 5) / 10);
        }
        return pct > 0 ? ScaleStatValue(base, pct * 10, limits) : 0;
    };

    out.max_hp = scale_base_stat(req.base_max_hp, 0u, 5u, true);
    out.power = scale_base_stat(req.base_power, 1u, 6u, false);
    out.defense = scale_base_stat(req.base_defense, 2u, 7u, false);
    out.agility = scale_base_stat(req.base_agility, 3u, 8u, false);
    out.intelligence = scale_base_stat(req.base_intelligence, 4u, 9u, false);

    u8 elem_count = 0u;
    out.palette_id = 0u;
    for (u8 i = 0u; i < 5u; ++i) {
        if (aff[i] > 0) {
            out.palette_id = static_cast<u8>(i + 1u);
            ++elem_count;
        }
    }
    if (elem_count >= 2u) out.palette_id = 6u;

    out.resistances[0u] = AffinityResistance(0u, aff[0u]);
    out.resistances[1u] = AffinityResistance(0u, aff[1u]);
    out.resistances[2u] = AffinityResistance(0u, aff[2u]);
    out.resistances[3u] = 2u;
    out.resistances[4u] = 2u;
    out.resistances[5u] = AffinityResistance(2u, aff[4u]);
    out.resistances[6u] = 2u;
    out.resistances[7u] = AffinityResistance(1u, aff[3u]);
    out.resistances[8u] = AffinityResistance(1u, aff[3u]);

    for (const u8 ab : kDragonBaseAbilities[base_form]) {
        if (ab == 0u) break;
        out.abilities.push_back(ab);
    }
    const bool classic_cap = limits.IsClassic();
    if (aff[0u] > 0) {
        AppendUniqueCombo(0u, out.abilities, classic_cap);
        if (aff[9u] > 0) AppendUniqueCombo(5u, out.abilities, classic_cap);
        if (aff[3u] > 0) AppendUniqueCombo(0xEu, out.abilities, classic_cap);
    }
    if (aff[1u] > 0) {
        AppendUniqueCombo(1u, out.abilities, classic_cap);
        if (aff[9u] > 0) AppendUniqueCombo(6u, out.abilities, classic_cap);
    }
    if (aff[2u] > 0) {
        AppendUniqueCombo(2u, out.abilities, classic_cap);
        if (aff[9u] > 0) AppendUniqueCombo(7u, out.abilities, classic_cap);
    }
    if (aff[3u] > 0) {
        AppendUniqueCombo(3u, out.abilities, classic_cap);
        if (aff[9u] > 0) AppendUniqueCombo(8u, out.abilities, classic_cap);
    }
    if (aff[4u] > 0) {
        AppendUniqueCombo(4u, out.abilities, classic_cap);
        if (aff[9u] > 0) AppendUniqueCombo(9u, out.abilities, classic_cap);
    }
    if (aff[12u] > 0) AppendUniqueCombo(0xCu, out.abilities, classic_cap);
    if (aff[11u] > 0) AppendUniqueCombo(0xBu, out.abilities, classic_cap);
    if (aff[9u] > 0) AppendUniqueCombo(0xDu, out.abilities, classic_cap);
    out.abilities.push_back(kAbilityRestoreForm);
    return out;
}

u32 ComputeShopDiscountPercent(ShopDiscountInput input) noexcept {
    if (input.has_flier && input.shop_accepts_flier) return kShopPercentFlier;
    return input.has_coupons ? kShopPercentCoupons : kShopPercentFull;
}

i64 ComputeShopBuyPrice(i64 base_price, u32 discount_percent, const RuleLimits& limits) noexcept {
    if (base_price < 0) return 0;
    if (limits.IsClassic()) {
        const u32 scaled = (static_cast<u32>(base_price) * (discount_percent & 0xFFFFu)) / kShopPercentFull;
        return scaled == 0u ? 1 : static_cast<i64>(scaled);
    }
    const i64 scaled = SatMul(base_price, static_cast<i64>(discount_percent)) / static_cast<i64>(kShopPercentFull);
    return std::max<i64>(1, scaled);
}

i64 ComputeShopSellPrice(i64 base_price, u32 item_category, u32 item_id, bool is_antique_shop,
                         const RuleLimits& limits) noexcept {
    if (base_price < 0) return 0;
    const u32 cat = item_category & 0xFFu;
    if (is_antique_shop && cat == 0u && ((item_id - kAntiqueFirstItem) & 0xFFu) < kAntiqueItemCount) {
        if (limits.IsClassic()) {
            return static_cast<i64>((static_cast<u32>(base_price) & 0xFFFFu) * static_cast<u32>(kAntiqueMultiplier));
        }
        return SatMul(base_price, kAntiqueMultiplier);
    }
    if (limits.IsClassic()) {
        return static_cast<i64>((static_cast<u32>(base_price) & 0xFFFFu) >> 1u);
    }
    return base_price / 2;
}

} // namespace bof3::sim_rules
