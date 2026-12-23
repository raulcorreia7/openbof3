#include "dragon_system.hpp"

#include <bof3/systems/enemy_scaling.hpp>

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr i64 kDefaultVanillaStatCap = systems::kDefaultPoolRefMax;
constexpr usize kAffinityElementCount = 5u;
constexpr usize kAffinityDragonCol = 10u;
constexpr usize kAffinityWarriorCol = 11u;
constexpr usize kAffinityBehemothCol = 13u;
constexpr usize kAffinityHpCol = 5u;
constexpr usize kAffinityPowerCol = 6u;
constexpr usize kAffinityDefenseCol = 7u;
constexpr usize kAffinitySpeedCol = 8u;
constexpr usize kAffinityIntelCol = 9u;
constexpr u8 kCharRyuYoung = 0u;
constexpr u8 kCharNinaYoung = 1u;
constexpr u8 kCharGarr = 2u;
constexpr u8 kCharTeepo = 3u;
constexpr u8 kCharRei = 4u;
constexpr u8 kCharMomo = 5u;
constexpr u8 kCharPeco = 6u;
constexpr u8 kCharRyuAdult = 7u;
constexpr u8 kCharNinaAdult = 8u;
constexpr u8 kCharRyuPajamas = 9u;
constexpr u8 kCharWhelp = 10u;

constexpr usize kAffinityGroupCount = 3u;
constexpr usize kAffinityLevelCount = 5u;
constexpr usize kPartyTrioCount = 3u;
constexpr usize kAffinityStatColCount = 10u;
constexpr usize kPartyFusionRecipeRow = 6u;
constexpr usize kDragonResistBaseIdx = 5u;
constexpr usize kDragonResistStatusAIdx = 6u;
constexpr usize kDragonResistStatusBIdx = 7u;
constexpr usize kDragonResistStatusCIdx = 8u;
constexpr u8 kDragonResistRankNeutral = 2u;
constexpr u8 kDragonResistRankBase = 5u;
constexpr u8 kDragonMultiElementPalette = 6u;
constexpr usize kStatMultHpIdx = 0u;
constexpr usize kStatMultPwrIdx = 1u;
constexpr usize kStatMultDefIdx = 2u;
constexpr usize kStatMultAglIdx = 3u;
constexpr usize kStatMultIntIdx = 4u;
constexpr f64 kTenthsScale = 10.0;
constexpr u32 kMutantZeroRollMax = 9u;
constexpr i32 kWeretigerPwrTenths = 20;
constexpr i32 kWeretigerDefTenths = 15;
constexpr i32 kWeretigerAglTenths = 15;
constexpr u32 kWeretigerFormId = 0x64u;
constexpr i32 kAffinityBonusBias = 2;
constexpr i32 kAffinityBonusMaxIndex = 4;
constexpr i64 kTenthsDivisor = 10;
constexpr std::array<i8, kAffinityLevelCount> kAffinityStatBonuses{-5, -2, 0, 3, 6};
constexpr std::array<std::array<u8, kAffinityLevelCount>, kAffinityGroupCount> kAffinityLevelBonus{{
    {0u, 1u, 2u, 6u, 7u},
    {2u, 2u, 2u, 5u, 6u},
    {4u, 4u, 5u, 6u, 7u},
}};

struct RecipeRow {
    std::array<u8, kDragonMaxGenes> genes{};
    DragonSpliceId splice = DragonSpliceId::Whelp;
    u8 palette = 0u;
};

// Verified against bof3-decomp origin/enhanced:src/overlays/battle/battle/15/battle_gene_menu.c
// (g_DragonFormRecipes, g_DragonFormPalettes).
constexpr std::array<RecipeRow, kDragonRecipeCount> kRecipeRows{{
    {{static_cast<u8>(GeneId::Infinity), static_cast<u8>(GeneId::Trance), static_cast<u8>(GeneId::Radiance)},
     DragonSpliceId::TrueKaiser,
     0x00u},
    {{static_cast<u8>(GeneId::Flame), static_cast<u8>(GeneId::Frost), static_cast<u8>(GeneId::Thunder)},
     DragonSpliceId::Trygon,
     0x07u},
    {{static_cast<u8>(GeneId::Miracle), static_cast<u8>(GeneId::Reverse), static_cast<u8>(GeneId::Thorn)},
     DragonSpliceId::Wildfire,
     0x07u},
    {{static_cast<u8>(GeneId::Infinity), static_cast<u8>(GeneId::Failure), kGeneEmptySlot},
     DragonSpliceId::FailureKaiser,
     0x00u},
    {{static_cast<u8>(GeneId::Infinity), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::BerserkKaiser, 0x00u},
    {{static_cast<u8>(GeneId::Failure), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::FailureWhelp, 0x00u},
    {{static_cast<u8>(GeneId::Fusion), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::Hybrid, 0x00u},
    {{static_cast<u8>(GeneId::Shadow), static_cast<u8>(GeneId::Trance), kGeneEmptySlot}, DragonSpliceId::Tiamat, 0x00u},
    {{static_cast<u8>(GeneId::Force), static_cast<u8>(GeneId::Trance), kGeneEmptySlot},
     DragonSpliceId::Myrmidon,
     0x07u},
    {{static_cast<u8>(GeneId::Miracle), static_cast<u8>(GeneId::Unknown), kGeneEmptySlot},
     DragonSpliceId::Mammoth,
     0x07u},
    {{static_cast<u8>(GeneId::Mutant), static_cast<u8>(GeneId::Unknown), kGeneEmptySlot}, DragonSpliceId::Pygmy, 0x00u},
}};

[[nodiscard]] constexpr bool HasGene(Span<const GeneId> genes, GeneId target) noexcept {
    return std::ranges::any_of(genes, [target](GeneId g) { return g == target; });
}

struct DragonGeneSeed {
    GeneId id = GeneId::Flame;
    StrView slug{};
    u16 ap_cost = 0u;
    std::array<i8, kDragonAffinityCount> affinities{};
};

constexpr std::array<i8, kDragonAffinityCount> kZeroAffinities{};

// Verified byte-for-byte against g_GeneAPCosts and g_GeneAffinityRows in battle_gene_menu.c.
// Display names are hydrated from GameContent::catalog ("dragon_gene" records).
constexpr std::array<DragonGeneSeed, kDragonGeneCount> kRetailGenes{{
    {GeneId::Flame, "flame", 5u, {1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {GeneId::Frost, "frost", 5u, {-1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {GeneId::Thunder, "thunder", 5u, {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {GeneId::Shadow, "shadow", 5u, {0, 0, 0, 1, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {GeneId::Radiance, "radiance", 5u, {0, 0, 0, -1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0}},
    {GeneId::Force, "force", 8u, {0, 0, 0, 0, 0, -1, 1, 0, 1, 0, 1, 1, 0, 0}},
    {GeneId::Defender, "defender", 8u, {0, 0, 0, 0, 0, 1, 0, 1, -1, 0, 1, 0, 1, 0}},
    {GeneId::Eldritch, "eldritch", 8u, {0, 0, 0, 0, 0, 0, -1, 0, 0, 1, 1, 0, 0, 0}},
    {GeneId::Miracle, "miracle", 16u, {0, 0, 0, 0, 0, 1, 1, 1, -1, 0, 0, 0, 0, 1}},
    {GeneId::Gross, "gross", 8u, {0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0}},
    {GeneId::Thorn, "thorn", 8u, {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2}},
    {GeneId::Reverse, "reverse", 3u, {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0}},
    {GeneId::Mutant, "mutant", 3u, kZeroAffinities},
    {GeneId::Unknown, "question", 8u, kZeroAffinities},
    {GeneId::Trance, "trance", 8u, kZeroAffinities},
    {GeneId::Failure, "failure", 1u, kZeroAffinities},
    {GeneId::Fusion, "fusion", 16u, kZeroAffinities},
    {GeneId::Infinity, "infinity", 40u, kZeroAffinities},
}};

std::array<DragonGeneDef, kDragonGeneCount> BuildGenes() {
    std::array<DragonGeneDef, kDragonGeneCount> out{};
    for (usize i = 0u; i < kDragonGeneCount; ++i) {
        const DragonGeneSeed& s = kRetailGenes[i];
        out[i] = DragonGeneDef{.id = s.id, .slug = s.slug, .ap_cost = s.ap_cost, .affinities = s.affinities};
    }
    return out;
}

struct DragonSpliceSeed {
    DragonSpliceId id = DragonSpliceId::Whelp;
    StrView slug{};
    std::array<u8, kDragonStatCount> multipliers_tenths{};
    std::array<u8, kDragonResistCount> resistances{};
    std::array<u8, kDragonMaxAbilities> abilities{};
    u8 ability_count = 0u;
    u8 palette_id = 0u;
    bool is_kaiser = false;
    bool controlled = true;
    bool berserk = false;
    bool requires_party_fusion = false;
};

constexpr std::array<u8, kDragonResistCount> kNeutralResists{2, 2, 2, 2, 2, 5, 2, 2, 2};

// Verified byte-for-byte against g_DragonBaseMultipliers, g_DragonBaseAbilities, g_DragonFormStats,
// and g_BattleFormAbilityIds in bof3-decomp origin/enhanced:src/overlays/battle/battle/15/battle_gene_menu.c.
// Display names are hydrated from GameContent::catalog ("dragon_splice" records).
constexpr std::array<DragonSpliceSeed, kDragonSpliceCount> kRetailSplices{{
    {DragonSpliceId::Whelp,
     "whelp",
     {12, 13, 12, 12, 10},
     kNeutralResists,
     {0x78, 0x08},
     2u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Elder,
     "elder",
     {18, 15, 15, 12, 10},
     kNeutralResists,
     {0x79, 0x0D},
     2u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Warrior,
     "warrior",
     {15, 20, 12, 15, 10},
     kNeutralResists,
     {0x02, 0x13},
     2u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Behemoth,
     "behemoth",
     {30, 20, 20, 8, 10},
     kNeutralResists,
     {0xE2, 0x0C, 0x0F},
     3u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::TrueKaiser,
     "kaiser_controlled",
     {30, 25, 25, 15, 15},
     {5, 5, 5, 5, 5, 5, 6, 6, 6},
     {0x83, 0x15, 0x36},
     3u,
     0u,
     true,
     true,
     false,
     false},
    {DragonSpliceId::Trygon,
     "trygon",
     {22, 18, 18, 12, 10},
     {6, 6, 6, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x7B, 0x7C, 0x79, 0x0D},
     5u,
     7u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Wildfire,
     "wildfire",
     {1, 25, 30, 20, 10},
     {6, 6, 6, 6, 6, 3, 6, 6, 6},
     {0x78, 0x0F},
     2u,
     7u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::FailureKaiser,
     "kaiser_failure",
     {12, 13, 12, 12, 10},
     kNeutralResists,
     {0x83, 0x15, 0x36},
     3u,
     0u,
     true,
     true,
     false,
     false},
    {DragonSpliceId::BerserkKaiser,
     "kaiser_berserk",
     {30, 25, 25, 15, 15},
     {5, 5, 5, 5, 5, 5, 6, 6, 6},
     {0x83, 0x36},
     2u,
     0u,
     true,
     false,
     true,
     false},
    {DragonSpliceId::FailureWhelp,
     "whelp_failure",
     {10, 10, 10, 10, 10},
     kNeutralResists,
     {0x78, 0x08},
     2u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Hybrid,
     "hybrid",
     {1, 1, 1, 1, 1},
     {1, 1, 1, 1, 1, 1, 1, 1, 1},
     {},
     0u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::Tiamat,
     "tiamat",
     {25, 18, 18, 10, 15},
     {2, 2, 2, 6, 2, 3, 6, 6, 6},
     {0x84, 0x7E, 0x33},
     3u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Myrmidon,
     "myrmidon",
     {18, 30, 12, 15, 10},
     kNeutralResists,
     {0x02, 0x13, 0x05, 0x04, 0x31, 0x1D, 0x9C, 0xDA},
     8u,
     7u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Mammoth,
     "mammoth",
     {100, 20, 0, 5, 10},
     kNeutralResists,
     {0x12, 0xE3},
     2u,
     7u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::Pygmy,
     "pygmy",
     {10, 1, 1, 30, 30},
     kNeutralResists,
     {0x79, 0x0D, 0xDB},
     3u,
     0u,
     false,
     true,
     false,
     false},
    {DragonSpliceId::FusionGarrMomo,
     "hybrid_0",
     {12, 12, 10, 15, 25},
     {2, 2, 2, 2, 6, 5, 2, 2, 2},
     {0x65, 0x62, 0x5D, 0x60, 0xE1},
     5u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionGarrMomoPlus,
     "hybrid_1",
     {12, 12, 10, 15, 30},
     {2, 2, 2, 2, 6, 5, 2, 2, 2},
     {0x65, 0x62, 0x5D, 0x60, 0x68, 0x63, 0xE1},
     7u,
     1u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionPecoA,
     "hybrid_2",
     {25, 15, 15, 8, 10},
     kNeutralResists,
     {0x30, 0x33, 0x79, 0xDC},
     4u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionPecoB,
     "hybrid_3",
     {25, 15, 15, 8, 10},
     kNeutralResists,
     {0x30, 0x33, 0x79, 0xDD},
     4u,
     1u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionNinaGarr,
     "hybrid_4",
     {20, 18, 18, 8, 10},
     {6, 1, 2, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x85, 0x5D},
     3u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionNinaGarrPlus,
     "hybrid_5",
     {25, 20, 20, 8, 10},
     {7, 2, 2, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x85, 0x5D},
     3u,
     1u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionRei,
     "hybrid_6",
     {15, 15, 12, 20, 10},
     kNeutralResists,
     {0xAB, 0x79, 0xDF},
     3u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionReiPlus,
     "hybrid_7",
     {15, 15, 12, 20, 10},
     kNeutralResists,
     {0xAB, 0x79, 0xE0},
     3u,
     1u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionMomo,
     "hybrid_8",
     {15, 15, 12, 10, 25},
     kNeutralResists,
     {0x54, 0x52, 0x55, 0x48, 0x73, 0xDE},
     6u,
     0u,
     false,
     true,
     false,
     true},
    {DragonSpliceId::FusionMomoPlus,
     "hybrid_9",
     {15, 15, 12, 10, 30},
     kNeutralResists,
     {0x54, 0x52, 0x55, 0x48, 0x73, 0x49, 0x6E, 0xDE},
     8u,
     1u,
     false,
     true,
     false,
     true},
}};

std::array<DragonSpliceDef, kDragonSpliceCount> BuildSplices() {
    std::array<DragonSpliceDef, kDragonSpliceCount> out{};
    for (usize i = 0u; i < kDragonSpliceCount; ++i) {
        const DragonSpliceSeed& s = kRetailSplices[i];
        DragonSpliceDef def{};
        def.id = s.id;
        def.slug = s.slug;
        def.multipliers_tenths = s.multipliers_tenths;
        def.resistances = s.resistances;
        def.abilities = s.abilities;
        def.ability_count = s.ability_count;
        def.palette_id = s.palette_id;
        def.is_kaiser = s.is_kaiser;
        def.controlled = s.controlled;
        def.berserk = s.berserk;
        def.requires_party_fusion = s.requires_party_fusion;
        out[i] = std::move(def);
    }
    return out;
}

// All 19 plchar field party-composition programs verified from origin/enhanced:src/overlays/plchar/plp*.
std::array<PlCharProgram, kPlCharProgramCount> BuildPlCharPrograms() noexcept {
    return {{
        {"plp012", {kCharRyuYoung, kCharNinaYoung, kCharGarr}, false, false, false, false},
        {"plp015", {kCharRyuYoung, kCharNinaYoung, kCharMomo}, false, false, false, false},
        {"plp016", {kCharRyuYoung, kCharNinaYoung, kCharPeco}, false, false, false, false},
        {"plp025", {kCharRyuYoung, kCharGarr, kCharMomo}, false, false, false, false},
        {"plp026", {kCharRyuYoung, kCharGarr, kCharPeco}, false, false, false, false},
        {"plp034", {kCharRyuYoung, kCharTeepo, kCharRei}, false, false, false, false},
        {"plp056", {kCharRyuYoung, kCharMomo, kCharPeco}, false, false, false, false},
        {"plp247", {kCharGarr, kCharRei, kCharRyuAdult}, true, false, true, false},
        {"plp257", {kCharGarr, kCharMomo, kCharRyuAdult}, true, false, true, false},
        {"plp267", {kCharGarr, kCharPeco, kCharRyuAdult}, true, false, true, false},
        {"plp278", {kCharGarr, kCharRyuAdult, kCharNinaAdult}, true, true, true, false},
        {"plp27a", {kCharGarr, kCharRyuAdult, kCharWhelp}, true, false, true, false},
        {"plp349", {kCharTeepo, kCharRei, kCharRyuPajamas}, false, false, false, true},
        {"plp457", {kCharRei, kCharMomo, kCharRyuAdult}, true, false, false, false},
        {"plp467", {kCharRei, kCharPeco, kCharRyuAdult}, true, false, false, false},
        {"plp478", {kCharRei, kCharRyuAdult, kCharNinaAdult}, true, true, false, false},
        {"plp567", {kCharMomo, kCharPeco, kCharRyuAdult}, true, false, false, false},
        {"plp578", {kCharMomo, kCharRyuAdult, kCharNinaAdult}, true, true, false, false},
        {"plp678", {kCharPeco, kCharRyuAdult, kCharNinaAdult}, true, true, false, false},
    }};
}

[[nodiscard]] constexpr i8 AffinityStatBonus(i32 total) noexcept {
    const i32 idx = std::clamp(total + kAffinityBonusBias, 0, kAffinityBonusMaxIndex);
    return kAffinityStatBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] constexpr u8 AffinityResistRank(usize group, i32 total) noexcept {
    const i32 idx = std::clamp(total + kAffinityBonusBias, 0, kAffinityBonusMaxIndex);
    return kAffinityLevelBonus[group][static_cast<usize>(idx)];
}

[[nodiscard]] i64 ScaleStatByTenths(i64 base_val, i32 tenths, i64 floor_val, bool vanilla_caps) noexcept {
    if (tenths <= 0) return floor_val;
    const i64 scaled = std::max(floor_val, (base_val * static_cast<i64>(tenths)) / kTenthsDivisor);
    return vanilla_caps ? std::min(scaled, kDefaultVanillaStatCap) : scaled;
}

[[nodiscard]] constexpr bool SameTripletSorted(std::array<u8, kPartyTrioCount> a,
                                               std::array<u8, kPartyTrioCount> b) noexcept {
    std::ranges::sort(a);
    std::ranges::sort(b);
    return a == b;
}

struct FusionPairRule {
    std::array<u8, kPlCharPartySize> first_ids{};
    u8 first_count = 0u;
    std::array<u8, kPlCharPartySize> second_ids{};
    u8 second_count = 0u;
    GeneId boost_gene = GeneId::Empty;
    DragonSpliceId base_form = DragonSpliceId::Whelp;
    DragonSpliceId boosted_form = DragonSpliceId::Whelp;
};

constexpr std::array<FusionPairRule, 5u> kFusionPairRules{{
    {{kCharNinaYoung, kCharNinaAdult, 0u},
     2u,
     {kCharGarr, kCharPeco, 0u},
     2u,
     GeneId::Eldritch,
     DragonSpliceId::FusionGarrMomo,
     DragonSpliceId::FusionGarrMomoPlus},
    {{kCharGarr, 0u, 0u},
     1u,
     {kCharRei, kCharMomo, 0u},
     2u,
     GeneId::Empty,
     DragonSpliceId::TrueKaiser,
     DragonSpliceId::TrueKaiser},
    {{kCharRei, 0u, 0u},
     1u,
     {kCharMomo, kCharNinaAdult, kCharNinaYoung},
     3u,
     GeneId::Force,
     DragonSpliceId::FusionRei,
     DragonSpliceId::FusionReiPlus},
    {{kCharMomo, 0u, 0u},
     1u,
     {kCharNinaAdult, kCharNinaYoung, kCharPeco},
     3u,
     GeneId::Unknown,
     DragonSpliceId::FusionMomo,
     DragonSpliceId::FusionMomoPlus},
    {{kCharPeco, 0u, 0u},
     1u,
     {kCharGarr, kCharRei, 0u},
     2u,
     GeneId::Shadow,
     DragonSpliceId::FusionPecoA,
     DragonSpliceId::FusionPecoB},
}};

[[nodiscard]] constexpr bool MatchesCharList(u8 value, const std::array<u8, kPlCharPartySize>& ids, u8 count) noexcept {
    for (u8 i = 0u; i < count; ++i) {
        if (ids[i] == value) return true;
    }
    return false;
}

[[nodiscard]] Opt<DragonSpliceId> TryFusionPair(u8 first, u8 second, Span<const GeneId> genes,
                                                u8& out_palette) noexcept {
    for (const FusionPairRule& rule : kFusionPairRules) {
        if (!MatchesCharList(first, rule.first_ids, rule.first_count)) continue;
        if (!MatchesCharList(second, rule.second_ids, rule.second_count)) continue;
        const bool boosted = rule.boost_gene != GeneId::Empty && HasGene(genes, rule.boost_gene);
        out_palette = boosted ? 1u : 0u;
        return boosted ? rule.boosted_form : rule.base_form;
    }
    return std::nullopt;
}

void AccumulateBaseAffinities(DragonAffinityTotals& totals, Span<const GeneId> genes,
                              const std::array<DragonGeneDef, kDragonGeneCount>& defs) noexcept {
    for (const GeneId g : genes) {
        if (g == GeneId::Thorn || g == GeneId::Reverse || g == GeneId::Mutant) continue;
        const auto idx = static_cast<usize>(g);
        if (idx >= kDragonGeneCount) continue;
        for (usize j = 0u; j < kDragonAffinityCount; ++j) {
            totals.values[j] += defs[idx].affinities[j];
        }
    }
}

void ApplyReverseModifier(DragonAffinityTotals& totals, Span<const GeneId> genes) noexcept {
    for (const GeneId g : genes) {
        if (g != GeneId::Reverse) continue;
        for (usize j = 0u; j < kAffinityStatColCount; ++j) totals.values[j] *= -1;
    }
}

void ApplyThornModifier(DragonAffinityTotals& totals, Span<const GeneId> genes) noexcept {
    for (const GeneId g : genes) {
        if (g != GeneId::Thorn) continue;
        for (i32& v : totals.values) v *= 2;
    }
}

void ApplyMutantModifier(DragonAffinityTotals& totals, Span<const GeneId> genes, sim::DeterministicRng& rng) noexcept {
    for (const GeneId g : genes) {
        if (g != GeneId::Mutant) continue;
        for (i32& v : totals.values) {
            const bool mutate = (v == 0) ? (rng.Range(0u, kMutantZeroRollMax) == 0u) : (rng.Range(0u, 1u) != 0u);
            if (mutate) v += (rng.Range(0u, 1u) != 0u) ? 1 : -1;
        }
    }
}

} // namespace

DragonSystem::DragonSystem()
    : m_genes(BuildGenes()), m_splices(BuildSplices()), m_plchar_programs(BuildPlCharPrograms()) {}

void DragonSystem::HydrateFromCatalog(const sim::PrototypeDb& catalog) {
    for (DragonGeneDef& gene : m_genes) {
        const auto* rec = catalog.find("dragon_gene", gene.slug);
        if (rec == nullptr) continue;
        if (const auto it = rec->strings.find("name"); it != rec->strings.end()) gene.name = it->second;
        if (const auto it = rec->numbers.find("ap_cost"); it != rec->numbers.end()) {
            gene.ap_cost = static_cast<u16>(std::max(0.0, it->second));
        }
    }
    constexpr std::array<cstr, kDragonStatCount> kMultKeys{"hp_mult", "pwr_mult", "def_mult", "agl_mult", "intel_mult"};
    for (DragonSpliceDef& splice : m_splices) {
        const auto* rec = catalog.find("dragon_splice", splice.slug);
        if (rec == nullptr) continue;
        if (const auto it = rec->strings.find("name"); it != rec->strings.end()) splice.name = it->second;
        for (usize i = 0u; i < kDragonStatCount; ++i) {
            if (const auto it = rec->numbers.find(kMultKeys[i]); it != rec->numbers.end()) {
                splice.multipliers_tenths[i] = static_cast<u8>(std::max(0.0, it->second * kTenthsScale));
            }
        }
    }
}

const DragonGeneDef& DragonSystem::Gene(GeneId id) const noexcept {
    const auto idx = static_cast<usize>(id);
    return m_genes[idx < kDragonGeneCount ? idx : 0u];
}

const DragonSpliceDef& DragonSystem::Splice(DragonSpliceId id) const noexcept {
    const auto idx = static_cast<usize>(id);
    return m_splices[idx < kDragonSpliceCount ? idx : 0u];
}

const PlCharProgram* DragonSystem::FindPlCharProgram(u8 c0, u8 c1, u8 c2) const noexcept {
    const std::array<u8, kPartyTrioCount> target{c0, c1, c2};
    for (const PlCharProgram& prog : m_plchar_programs) {
        if (SameTripletSorted(prog.party_char_ids, target)) return &prog;
    }
    return nullptr;
}

u16 DragonSystem::ComputeGeneApCost(Span<const GeneId> genes) const noexcept {
    u16 total = 0u;
    const usize count = std::min(genes.size(), kDragonMaxGenes);
    for (usize i = 0u; i < count; ++i) {
        const auto idx = static_cast<usize>(genes[i]);
        if (idx < kDragonGeneCount) total = static_cast<u16>(total + m_genes[idx].ap_cost);
    }
    return total;
}

DragonAffinityTotals DragonSystem::ComputeAffinities(Span<const GeneId> genes,
                                                     sim::DeterministicRng* rng) const noexcept {
    DragonAffinityTotals totals{};
    const Span<const GeneId> active = genes.subspan(0u, std::min(genes.size(), kDragonMaxGenes));
    AccumulateBaseAffinities(totals, active, m_genes);
    ApplyReverseModifier(totals, active);
    ApplyThornModifier(totals, active);
    if (rng != nullptr) ApplyMutantModifier(totals, active, *rng);
    return totals;
}

Opt<DragonSpliceId> DragonSystem::MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                   u8& out_palette) noexcept {
    if (!HasGene(genes, GeneId::Fusion) || living_other_char_ids.size() < 2u) return std::nullopt;
    const u8 a = living_other_char_ids[0];
    const u8 b = living_other_char_ids[1];
    if (const auto hit = TryFusionPair(a, b, genes, out_palette)) return hit;
    return TryFusionPair(b, a, genes, out_palette);
}

Opt<DragonSpliceId> DragonSystem::MatchRecipeRow(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                 u8& out_palette, bool& out_fusion) noexcept {
    out_fusion = false;
    for (usize row_idx = 0u; row_idx < kRecipeRows.size(); ++row_idx) {
        if (row_idx == kPartyFusionRecipeRow) {
            if (const auto fused = MatchPartyFusion(genes, living_other_char_ids, out_palette)) {
                out_fusion = true;
                return fused;
            }
            continue;
        }
        const RecipeRow& row = kRecipeRows[row_idx];
        bool matched = true;
        for (const u8 req : row.genes) {
            if (req == kGeneEmptySlot) continue;
            if (!HasGene(genes, static_cast<GeneId>(req))) {
                matched = false;
                break;
            }
        }
        if (matched) {
            out_palette = row.palette;
            return row.splice;
        }
    }
    return std::nullopt;
}

void DragonSystem::PopulateFromSpecialRow(DragonSpliceResult& out, DragonSpliceId id) const noexcept {
    const DragonSpliceDef& def = Splice(id);
    out.form = id;
    out.palette_id = def.palette_id;
    for (usize i = 0u; i < kDragonStatCount; ++i) out.multipliers_tenths[i] = def.multipliers_tenths[i];
    out.resistances = def.resistances;
    out.abilities = def.abilities;
    out.ability_count = def.ability_count;
    out.is_kaiser = def.is_kaiser;
    out.controlled = def.controlled;
    out.berserk = def.berserk;
}

void DragonSystem::PopulateFromAffinity(DragonSpliceResult& out, Span<const GeneId> genes,
                                        sim::DeterministicRng* rng) const noexcept {
    const DragonAffinityTotals aff = ComputeAffinities(genes, rng);
    DragonSpliceId base_form = DragonSpliceId::Whelp;
    if (aff.values[kAffinityBehemothCol] > 0) {
        base_form = DragonSpliceId::Behemoth;
    } else if (aff.values[kAffinityWarriorCol] > 0) {
        base_form = DragonSpliceId::Warrior;
    } else if (aff.values[kAffinityDragonCol] >= 2) {
        base_form = DragonSpliceId::Elder;
    }

    const DragonSpliceDef& def = Splice(base_form);
    out.form = base_form;
    out.multipliers_tenths[kStatMultHpIdx] =
        def.multipliers_tenths[kStatMultHpIdx] + AffinityStatBonus(aff.values[kAffinityHpCol]);
    out.multipliers_tenths[kStatMultPwrIdx] =
        def.multipliers_tenths[kStatMultPwrIdx] + AffinityStatBonus(aff.values[kAffinityPowerCol]);
    out.multipliers_tenths[kStatMultDefIdx] =
        def.multipliers_tenths[kStatMultDefIdx] + AffinityStatBonus(aff.values[kAffinityDefenseCol]);
    out.multipliers_tenths[kStatMultAglIdx] =
        def.multipliers_tenths[kStatMultAglIdx] + AffinityStatBonus(aff.values[kAffinitySpeedCol]);
    out.multipliers_tenths[kStatMultIntIdx] =
        def.multipliers_tenths[kStatMultIntIdx] + AffinityStatBonus(aff.values[kAffinityIntelCol]);

    u8 positive_elements = 0u;
    u8 palette = 0u;
    for (usize i = 0u; i < kAffinityElementCount; ++i) {
        out.resistances[i] = AffinityResistRank(0u, aff.values[i]);
        if (aff.values[i] > 0) {
            palette = static_cast<u8>(i + 1u);
            ++positive_elements;
        }
    }
    out.palette_id = positive_elements >= 2u ? kDragonMultiElementPalette : palette;
    out.resistances[kDragonResistBaseIdx] = kDragonResistRankBase;
    out.resistances[kDragonResistStatusAIdx] = kDragonResistRankNeutral;
    out.resistances[kDragonResistStatusBIdx] = kDragonResistRankNeutral;
    out.resistances[kDragonResistStatusCIdx] = kDragonResistRankNeutral;
    out.abilities = def.abilities;
    out.ability_count = def.ability_count;
}

DragonSpliceResult DragonSystem::ResolveSplice(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                               sim::DeterministicRng* rng) const noexcept {
    DragonSpliceResult out{};
    const usize count = std::min(genes.size(), kDragonMaxGenes);
    for (usize i = 0u; i < count; ++i) out.genes[i] = static_cast<u8>(genes[i]);
    out.gene_count = static_cast<u8>(count);
    out.total_ap_cost = ComputeGeneApCost(genes);

    u8 palette = 0u;
    bool fused = false;
    if (const auto match = MatchRecipeRow(genes, living_other_char_ids, palette, fused)) {
        PopulateFromSpecialRow(out, *match);
        out.palette_id = palette;
        out.used_party_fusion = fused;
        return out;
    }

    PopulateFromAffinity(out, genes, rng);
    return out;
}

DragonSpliceResult DragonSystem::EnterDragonForm(entt::registry& reg, entt::entity actor, Span<const GeneId> genes,
                                                 Span<const u8> living_other_char_ids, sim::DeterministicRng* rng,
                                                 bool vanilla_caps, sim::EventBus* bus) const {
    const DragonSpliceResult result = ResolveSplice(genes, living_other_char_ids, rng);
    if (actor == entt::null || !reg.valid(actor)) return result;

    auto& base = reg.get_or_emplace<systems::BaseAttributes>(actor);
    auto& elem = reg.get_or_emplace<ElementalAffinity>(actor);
    auto& saved = reg.get_or_emplace<DragonSavedState>(actor);
    if (!saved.active) {
        saved.original_base = base;
        saved.original_affinity = elem;
    }
    saved.active = true;
    saved.active_splice_id = static_cast<u32>(result.form);
    saved.ap_per_turn = result.total_ap_cost;
    saved.controlled = result.controlled;
    saved.berserk = result.berserk;

    const systems::BaseAttributes& ref = saved.original_base;
    base.max_hp = ScaleStatByTenths(ref.max_hp, result.multipliers_tenths[0], 1, vanilla_caps);
    base.power = ScaleStatByTenths(ref.power, result.multipliers_tenths[1], 1, vanilla_caps);
    base.defense = ScaleStatByTenths(ref.defense, result.multipliers_tenths[2], 1, vanilla_caps);
    base.agility = ScaleStatByTenths(ref.agility, result.multipliers_tenths[kStatMultAglIdx], 1, vanilla_caps);
    base.intelligence =
        ScaleStatByTenths(ref.intelligence, result.multipliers_tenths[kStatMultIntIdx], 1, vanilla_caps);
    elem.resistance = result.resistances;

    auto& form = reg.get_or_emplace<DragonForm>(actor);
    form.form_id = static_cast<u32>(result.form);
    form.genes = {result.genes[0], result.genes[1], result.genes[2]};
    form.gene_count = result.gene_count;
    form.ap_per_turn = result.total_ap_cost;
    form.active = true;

    systems::MarkStatsDirty(reg, actor);
    (void)systems::ResolveDirtyStats(reg);
    if (auto* vitals = reg.try_get<systems::Vitals>(actor)) {
        vitals->hp = base.max_hp;
    }
    if (bus != nullptr) {
        bus->Emit<DragonTransformed>(
            DragonTransformed{.actor = actor, .form_id = static_cast<u32>(result.form), .active = true});
    }
    return result;
}

DragonUpkeepOutcome DragonSystem::StepUpkeep(entt::registry& reg, entt::entity actor, sim::EventBus* bus,
                                             const sim::RulePipelineRegistry* rules) {
    DragonUpkeepOutcome out{};
    if (actor == entt::null || !reg.valid(actor)) return out;
    const auto* saved = reg.try_get<DragonSavedState>(actor);
    auto* vitals = reg.try_get<systems::Vitals>(actor);
    if (saved == nullptr || !saved->active || vitals == nullptr) return out;

    const std::array<std::pair<StrView, f64>, 3u> params{{
        {"form_id", static_cast<f64>(saved->active_splice_id)},
        {"remaining_ap", static_cast<f64>(vitals->ap)},
        {"berserk", saved->berserk ? 1.0 : 0.0},
    }};
    const f64 modded = scripting::EvaluateDragonApDrain(rules, static_cast<f64>(saved->ap_per_turn), actor, params);
    const i64 cost = std::max<i64>(0, static_cast<i64>(std::llround(modded)));
    if (vitals->ap < cost) {
        out.reverted = RevertDragonForm(reg, actor, bus);
        out.remaining_ap = vitals->ap;
        return out;
    }
    vitals->ap -= cost;
    out.drained = true;
    out.ap_spent = cost;
    out.remaining_ap = vitals->ap;
    if (cost > 0 && vitals->ap == 0) {
        out.reverted = RevertDragonForm(reg, actor, bus);
    }
    return out;
}

bool DragonSystem::RevertDragonForm(entt::registry& reg, entt::entity actor, sim::EventBus* bus) {
    if (actor == entt::null || !reg.valid(actor)) return false;
    auto* saved = reg.try_get<DragonSavedState>(actor);
    if (saved == nullptr || !saved->active) return false;
    const u32 old_form = saved->active_splice_id;

    if (auto* base = reg.try_get<systems::BaseAttributes>(actor)) *base = saved->original_base;
    if (auto* elem = reg.try_get<ElementalAffinity>(actor)) *elem = saved->original_affinity;
    if (auto* form = reg.try_get<DragonForm>(actor)) {
        form->active = false;
        form->ap_per_turn = 0u;
    }
    saved->active = false;
    saved->berserk = false;
    saved->controlled = true;

    systems::MarkStatsDirty(reg, actor);
    (void)systems::ResolveDirtyStats(reg);
    if (auto* vitals = reg.try_get<systems::Vitals>(actor)) {
        if (const auto* base = reg.try_get<systems::BaseAttributes>(actor)) {
            vitals->hp = std::min(vitals->hp, base->max_hp);
        }
    }
    if (bus != nullptr) {
        bus->Emit<DragonTransformed>(DragonTransformed{.actor = actor, .form_id = old_form, .active = false});
    }
    return true;
}

bool DragonSystem::EnterWeretiger(entt::registry& reg, entt::entity actor, bool vanilla_caps, sim::EventBus* bus) {
    if (actor == entt::null || !reg.valid(actor)) return false;
    auto& base = reg.get_or_emplace<systems::BaseAttributes>(actor);
    auto& saved = reg.get_or_emplace<WeretigerSavedState>(actor);
    if (!saved.active) saved.original_base = base;
    saved.active = true;
    saved.berserk = true;

    // Rei Weretiger significantly raises Attack/Agility/Defense and goes berserk until reverted.
    base.power = ScaleStatByTenths(saved.original_base.power, kWeretigerPwrTenths, 1, vanilla_caps);
    base.defense = ScaleStatByTenths(saved.original_base.defense, kWeretigerDefTenths, 1, vanilla_caps);
    base.agility = ScaleStatByTenths(saved.original_base.agility, kWeretigerAglTenths, 1, vanilla_caps);

    auto& form = reg.get_or_emplace<DragonForm>(actor);
    form.weretiger = true;
    form.active = true;

    systems::MarkStatsDirty(reg, actor);
    (void)systems::ResolveDirtyStats(reg);
    if (bus != nullptr) {
        bus->Emit<DragonTransformed>(DragonTransformed{.actor = actor, .form_id = kWeretigerFormId, .active = true});
    }
    return true;
}

bool DragonSystem::RevertWeretiger(entt::registry& reg, entt::entity actor, sim::EventBus* bus) {
    if (actor == entt::null || !reg.valid(actor)) return false;
    auto* saved = reg.try_get<WeretigerSavedState>(actor);
    if (saved == nullptr || !saved->active) return false;
    if (auto* base = reg.try_get<systems::BaseAttributes>(actor)) *base = saved->original_base;
    if (auto* form = reg.try_get<DragonForm>(actor)) {
        form->weretiger = false;
        form->active = false;
    }
    saved->active = false;
    saved->berserk = false;
    systems::MarkStatsDirty(reg, actor);
    (void)systems::ResolveDirtyStats(reg);
    if (bus != nullptr) {
        bus->Emit<DragonTransformed>(DragonTransformed{.actor = actor, .form_id = kWeretigerFormId, .active = false});
    }
    return true;
}

entt::entity DragonSystem::SelectBerserkTarget(Span<const BerserkTargetCandidate> candidates,
                                               sim::DeterministicRng& rng) noexcept {
    u64 living_count = 0u;
    for (const auto& c : candidates) {
        if (c.alive && c.entity != entt::null) ++living_count;
    }
    if (living_count == 0u) return entt::null;
    const u64 pick = rng.Range(0u, living_count - 1u);
    u64 seen = 0u;
    for (const auto& c : candidates) {
        if (!c.alive || c.entity == entt::null) continue;
        if (seen == pick) return c.entity;
        ++seen;
    }
    return entt::null;
}

} // namespace bof3
