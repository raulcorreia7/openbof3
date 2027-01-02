#pragma once

// Pure stateless C++23 progression, economy, level-up, Master, Dragon Gene
// splicing, and shop pricing rules governed by RuleLimits.
// Headless: zero GPU, zero audio, zero filesystem, zero decomp headers.

#include <bof3/sim/rules/combat_rules.hpp>

#include <array>
#include <span>
#include <vector>

namespace bof3::sim_rules {

inline constexpr usize kDragonGeneCount = 18u;
inline constexpr usize kDragonAffinityCount = 14u;
inline constexpr usize kDragonBaseFormCount = 4u;
inline constexpr usize kDragonSpecialFormCount = 21u;
inline constexpr usize kDragonRecipeCount = 11u;
inline constexpr u8 kDragonGeneWildcard = 0xFFu;
inline constexpr u8 kAbilityRestoreForm = 0xD9u;

// Canonical zero-based Dragon Gene IDs matching BATTLE.EMI tables.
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

// Canonical special dragon form IDs (form_id = recipe_row + 4).
inline constexpr u8 kDragonFormTrueKaiser = 4u;
inline constexpr u8 kDragonFormFailureKaiser = 7u;
inline constexpr u8 kDragonFormBerserkKaiser = 8u;

inline constexpr std::array<u8, kDragonGeneCount> kDragonGeneApCosts{{
    5u,
    5u,
    5u,
    5u,
    5u,
    8u,
    8u,
    8u,
    16u,
    8u,
    8u,
    3u,
    3u,
    8u,
    8u,
    1u,
    16u,
    40u,
}};

struct LevelGrowthEntry {
    i64 exp_to_next = 0;
    i64 hp = 0;
    i64 ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    u32 ability = 0u;
    u32 extra_ability = 0u;
};

struct MasterGrowthModifiers {
    i64 hp = 0;
    i64 ap = 0;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;

    [[nodiscard]] bool operator==(const MasterGrowthModifiers&) const noexcept = default;
};

struct CharacterProgressionState {
    i64 level = 1;
    i64 exp = 0;
    i64 base_max_hp = 1;
    i64 base_max_ap = 0;
    i64 base_power = 0;
    i64 base_defense = 0;
    i64 base_agility = 0;
    i64 base_intelligence = 0;
    MasterGrowthModifiers master_mods{};
};

struct LevelUpOutcome {
    CharacterProgressionState updated{};
    i64 levels_gained = 0;
    std::vector<u32> learned_abilities{};
};

struct ZennyUpdateResult {
    i64 zenny = 0;
    bool succeeded = true;
    bool clamped = false;
};

struct DragonSpliceRequest {
    Span<const u8> genes{};
    i64 base_max_hp = 100;
    i64 base_power = 10;
    i64 base_defense = 10;
    i64 base_agility = 10;
    i64 base_intelligence = 10;
    u8 fatigue = 0u;
    // Active party character IDs (excluding active dragon caster) for Fusion gene resolution.
    Span<const u8> ally_character_ids{};
    u32 living_party_count = 1u;
};

struct DragonSpliceResult {
    u8 form_id = 0u;
    u8 palette_id = 0u;
    bool is_special_form = false;
    bool controlled_kaiser = false;
    bool berserk_kaiser = false;
    i64 initial_ap_cost = 0;
    i64 per_round_ap_upkeep = 0;
    i64 max_hp = 1;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    std::array<u8, kResistanceSlotCount> resistances{};
    std::vector<u32> abilities{};
};

struct ShopDiscountInput {
    bool has_coupons = false;
    bool has_flier = false;
    bool shop_accepts_flier = false;
};

// --- XP & Zenny rewards ---
[[nodiscard]] i64 ComputeExpShare(i64 total_exp, u32 eligible_recipients) noexcept;
[[nodiscard]] i64 ApplyExpGain(i64 current_exp, i64 gain, const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ComputeBattleZenny(i64 base_zenny, bool has_midas_stone) noexcept;
[[nodiscard]] ZennyUpdateResult ApplyZennyAdd(i64 current_zenny, i64 amount, const RuleLimits& limits) noexcept;
[[nodiscard]] ZennyUpdateResult TrySpendZenny(i64 current_zenny, i64 amount) noexcept;

// --- Character level-up + Master growth ---
[[nodiscard]] i64 ComputeTargetLevel(i64 total_exp, Span<const LevelGrowthEntry> growth_table,
                                     const RuleLimits& limits) noexcept;
[[nodiscard]] LevelUpOutcome ApplyCharacterLevelUps(const CharacterProgressionState& state,
                                                    Span<const LevelGrowthEntry> growth_table,
                                                    const RuleLimits& limits);

// --- Dragon Gene splicing (all 18 genes, 4 basic forms, 21 special/fusion forms) ---
[[nodiscard]] i64 ComputeDragonGeneApCost(Span<const u8> genes) noexcept;
[[nodiscard]] i64 ComputeDragonApUpkeep(i64 total_gene_ap_cost) noexcept;
[[nodiscard]] DragonSpliceResult ResolveDragonSplice(const DragonSpliceRequest& req, DeterministicRng& rng,
                                                     const RuleLimits& limits);

// --- Shop buy & sell pricing ---
[[nodiscard]] u32 ComputeShopDiscountPercent(ShopDiscountInput input) noexcept;
[[nodiscard]] i64 ComputeShopBuyPrice(i64 base_price, u32 discount_percent, const RuleLimits& limits) noexcept;
[[nodiscard]] i64 ComputeShopSellPrice(i64 base_price, u32 item_category, u32 item_id, bool is_antique_shop,
                                       const RuleLimits& limits) noexcept;

} // namespace bof3::sim_rules
