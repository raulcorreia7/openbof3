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
    for (const GeneId g : genes) {
        if (g == target) return true;
    }
    return false;
}

[[nodiscard]] DragonGeneDef MakeGene(GeneId id, StrView slug, u16 cost, std::array<i8, kDragonAffinityCount> aff) {
    return DragonGeneDef{.id = id, .slug = slug, .ap_cost = cost, .affinities = aff};
}

// Verified byte-for-byte against g_GeneAPCosts and g_GeneAffinityRows in battle_gene_menu.c.
// Display names are hydrated from GameContent::catalog ("dragon_gene" records).
std::array<DragonGeneDef, kDragonGeneCount> BuildGenes() {
    constexpr std::array<i8, kDragonAffinityCount> kZero{};
    return {{
        MakeGene(GeneId::Flame, "flame", 5u, {1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}),
        MakeGene(GeneId::Frost, "frost", 5u, {-1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}),
        MakeGene(GeneId::Thunder, "thunder", 5u, {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}),
        MakeGene(GeneId::Shadow, "shadow", 5u, {0, 0, 0, 1, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0}),
        MakeGene(GeneId::Radiance, "radiance", 5u, {0, 0, 0, -1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0}),
        MakeGene(GeneId::Force, "force", 8u, {0, 0, 0, 0, 0, -1, 1, 0, 1, 0, 1, 1, 0, 0}),
        MakeGene(GeneId::Defender, "defender", 8u, {0, 0, 0, 0, 0, 1, 0, 1, -1, 0, 1, 0, 1, 0}),
        MakeGene(GeneId::Eldritch, "eldritch", 8u, {0, 0, 0, 0, 0, 0, -1, 0, 0, 1, 1, 0, 0, 0}),
        MakeGene(GeneId::Miracle, "miracle", 16u, {0, 0, 0, 0, 0, 1, 1, 1, -1, 0, 0, 0, 0, 1}),
        MakeGene(GeneId::Gross, "gross", 8u, {0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0}),
        MakeGene(GeneId::Thorn, "thorn", 8u, {2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2}),
        MakeGene(GeneId::Reverse, "reverse", 3u, {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0}),
        MakeGene(GeneId::Mutant, "mutant", 3u, kZero),
        MakeGene(GeneId::Unknown, "question", 8u, kZero),
        MakeGene(GeneId::Trance, "trance", 8u, kZero),
        MakeGene(GeneId::Failure, "failure", 1u, kZero),
        MakeGene(GeneId::Fusion, "fusion", 16u, kZero),
        MakeGene(GeneId::Infinity, "infinity", 40u, kZero),
    }};
}

[[nodiscard]] DragonSpliceDef MakeSplice(DragonSpliceId id, StrView slug, std::array<u8, kDragonStatCount> mults,
                                         std::array<u8, kDragonResistCount> resists,
                                         std::initializer_list<u8> abilities, u8 palette = 0u, bool is_kaiser = false,
                                         bool controlled = true, bool berserk = false, bool fusion = false) {
    DragonSpliceDef def{};
    def.id = id;
    def.slug = slug;
    def.multipliers_tenths = mults;
    def.resistances = resists;
    u8 n = 0u;
    for (const u8 a : abilities) {
        if (n >= kDragonMaxAbilities) break;
        def.abilities[n++] = a;
    }
    def.ability_count = n;
    def.palette_id = palette;
    def.is_kaiser = is_kaiser;
    def.controlled = controlled;
    def.berserk = berserk;
    def.requires_party_fusion = fusion;
    return def;
}

// Verified byte-for-byte against g_DragonBaseMultipliers, g_DragonBaseAbilities, g_DragonFormStats,
// and g_BattleFormAbilityIds in bof3-decomp origin/enhanced:src/overlays/battle/battle/15/battle_gene_menu.c.
// Display names are hydrated from GameContent::catalog ("dragon_splice" records).
std::array<DragonSpliceDef, kDragonSpliceCount> BuildSplices() {
    constexpr std::array<u8, kDragonResistCount> kNeutral{2, 2, 2, 2, 2, 5, 2, 2, 2};
    return {{
        MakeSplice(DragonSpliceId::Whelp, "whelp", {12, 13, 12, 12, 10}, kNeutral, {0x78, 0x08}),
        MakeSplice(DragonSpliceId::Elder, "elder", {18, 15, 15, 12, 10}, kNeutral, {0x79, 0x0D}),
        MakeSplice(DragonSpliceId::Warrior, "warrior", {15, 20, 12, 15, 10}, kNeutral, {0x02, 0x13}),
        MakeSplice(DragonSpliceId::Behemoth, "behemoth", {30, 20, 20, 8, 10}, kNeutral, {0xE2, 0x0C, 0x0F}),
        MakeSplice(DragonSpliceId::TrueKaiser, "kaiser_controlled", {30, 25, 25, 15, 15}, {5, 5, 5, 5, 5, 5, 6, 6, 6},
                   {0x83, 0x15, 0x36}, 0u, true, true, false),
        MakeSplice(DragonSpliceId::Trygon, "trygon", {22, 18, 18, 12, 10}, {6, 6, 6, 2, 2, 5, 2, 2, 2},
                   {0x7A, 0x7B, 0x7C, 0x79, 0x0D}, 7u),
        MakeSplice(DragonSpliceId::Wildfire, "wildfire", {1, 25, 30, 20, 10}, {6, 6, 6, 6, 6, 3, 6, 6, 6}, {0x78, 0x0F},
                   7u),
        MakeSplice(DragonSpliceId::FailureKaiser, "kaiser_failure", {12, 13, 12, 12, 10}, kNeutral, {0x83, 0x15, 0x36},
                   0u, true, true, false),
        MakeSplice(DragonSpliceId::BerserkKaiser, "kaiser_berserk", {30, 25, 25, 15, 15}, {5, 5, 5, 5, 5, 5, 6, 6, 6},
                   {0x83, 0x36}, 0u, true, false, true),
        MakeSplice(DragonSpliceId::FailureWhelp, "whelp_failure", {10, 10, 10, 10, 10}, kNeutral, {0x78, 0x08}),
        MakeSplice(DragonSpliceId::Hybrid, "hybrid", {1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1, 1, 1, 1}, {}, 0u, false, true,
                   false, true),
        MakeSplice(DragonSpliceId::Tiamat, "tiamat", {25, 18, 18, 10, 15}, {2, 2, 2, 6, 2, 3, 6, 6, 6},
                   {0x84, 0x7E, 0x33}),
        MakeSplice(DragonSpliceId::Myrmidon, "myrmidon", {18, 30, 12, 15, 10}, kNeutral,
                   {0x02, 0x13, 0x05, 0x04, 0x31, 0x1D, 0x9C, 0xDA}, 7u),
        MakeSplice(DragonSpliceId::Mammoth, "mammoth", {100, 20, 0, 5, 10}, kNeutral, {0x12, 0xE3}, 7u),
        MakeSplice(DragonSpliceId::Pygmy, "pygmy", {10, 1, 1, 30, 30}, kNeutral, {0x79, 0x0D, 0xDB}),
        MakeSplice(DragonSpliceId::FusionGarrMomo, "hybrid_0", {12, 12, 10, 15, 25}, {2, 2, 2, 2, 6, 5, 2, 2, 2},
                   {0x65, 0x62, 0x5D, 0x60, 0xE1}, 0u, false, true, false, true),
        MakeSplice(DragonSpliceId::FusionGarrMomoPlus, "hybrid_1", {12, 12, 10, 15, 30}, {2, 2, 2, 2, 6, 5, 2, 2, 2},
                   {0x65, 0x62, 0x5D, 0x60, 0x68, 0x63, 0xE1}, 1u, false, true, false, true),
        MakeSplice(DragonSpliceId::FusionPecoA, "hybrid_2", {25, 15, 15, 8, 10}, kNeutral, {0x30, 0x33, 0x79, 0xDC}, 0u,
                   false, true, false, true),
        MakeSplice(DragonSpliceId::FusionPecoB, "hybrid_3", {25, 15, 15, 8, 10}, kNeutral, {0x30, 0x33, 0x79, 0xDD}, 1u,
                   false, true, false, true),
        MakeSplice(DragonSpliceId::FusionNinaGarr, "hybrid_4", {20, 18, 18, 8, 10}, {6, 1, 2, 2, 2, 5, 2, 2, 2},
                   {0x7A, 0x85, 0x5D}, 0u, false, true, false, true),
        MakeSplice(DragonSpliceId::FusionNinaGarrPlus, "hybrid_5", {25, 20, 20, 8, 10}, {7, 2, 2, 2, 2, 5, 2, 2, 2},
                   {0x7A, 0x85, 0x5D}, 1u, false, true, false, true),
        MakeSplice(DragonSpliceId::FusionRei, "hybrid_6", {15, 15, 12, 20, 10}, kNeutral, {0xAB, 0x79, 0xDF}, 0u, false,
                   true, false, true),
        MakeSplice(DragonSpliceId::FusionReiPlus, "hybrid_7", {15, 15, 12, 20, 10}, kNeutral, {0xAB, 0x79, 0xE0}, 1u,
                   false, true, false, true),
        MakeSplice(DragonSpliceId::FusionMomo, "hybrid_8", {15, 15, 12, 10, 25}, kNeutral,
                   {0x54, 0x52, 0x55, 0x48, 0x73, 0xDE}, 0u, false, true, false, true),
        MakeSplice(DragonSpliceId::FusionMomoPlus, "hybrid_9", {15, 15, 12, 10, 30}, kNeutral,
                   {0x54, 0x52, 0x55, 0x48, 0x73, 0x49, 0x6E, 0xDE}, 1u, false, true, false, true),
    }};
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
    const i32 idx = std::clamp(total + 2, 0, 4);
    return kAffinityStatBonuses[static_cast<usize>(idx)];
}

[[nodiscard]] constexpr u8 AffinityResistRank(usize group, i32 total) noexcept {
    const i32 idx = std::clamp(total + 2, 0, 4);
    return kAffinityLevelBonus[group][static_cast<usize>(idx)];
}

[[nodiscard]] i64 ScaleStatByTenths(i64 base_val, i32 tenths, i64 floor_val, bool vanilla_caps) noexcept {
    if (tenths <= 0) return floor_val;
    const i64 scaled = std::max(floor_val, (base_val * static_cast<i64>(tenths)) / 10);
    return vanilla_caps ? std::min(scaled, kDefaultVanillaStatCap) : scaled;
}

[[nodiscard]] constexpr bool SameTripletSorted(std::array<u8, kPartyTrioCount> a,
                                               std::array<u8, kPartyTrioCount> b) noexcept {
    std::ranges::sort(a);
    std::ranges::sort(b);
    return a == b;
}

[[nodiscard]] Opt<DragonSpliceId> TryFusionPair(u8 first, u8 second, Span<const GeneId> genes,
                                                u8& out_palette) noexcept {
    if ((first == kCharNinaYoung || first == kCharNinaAdult) && (second == kCharGarr || second == kCharPeco)) {
        const bool boosted = HasGene(genes, GeneId::Eldritch);
        out_palette = boosted ? 1u : 0u;
        return boosted ? DragonSpliceId::FusionGarrMomoPlus : DragonSpliceId::FusionGarrMomo;
    }
    if (first == kCharGarr && (second == kCharRei || second == kCharMomo)) {
        out_palette = 0u;
        return DragonSpliceId::TrueKaiser;
    }
    if (first == kCharRei && (second == kCharMomo || second == kCharNinaAdult || second == kCharNinaYoung)) {
        const bool boosted = HasGene(genes, GeneId::Force);
        out_palette = boosted ? 1u : 0u;
        return boosted ? DragonSpliceId::FusionReiPlus : DragonSpliceId::FusionRei;
    }
    if (first == kCharMomo && (second == kCharNinaAdult || second == kCharNinaYoung || second == kCharPeco)) {
        const bool boosted = HasGene(genes, GeneId::Unknown);
        out_palette = boosted ? 1u : 0u;
        return boosted ? DragonSpliceId::FusionMomoPlus : DragonSpliceId::FusionMomo;
    }
    if (first == kCharPeco && (second == kCharGarr || second == kCharRei)) {
        const bool boosted = HasGene(genes, GeneId::Shadow);
        out_palette = boosted ? 1u : 0u;
        return boosted ? DragonSpliceId::FusionPecoB : DragonSpliceId::FusionPecoA;
    }
    return std::nullopt;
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
                splice.multipliers_tenths[i] = static_cast<u8>(std::max(0.0, it->second * 10.0));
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
    const usize count = std::min(genes.size(), kDragonMaxGenes);

    for (usize i = 0u; i < count; ++i) {
        const GeneId g = genes[i];
        if (g == GeneId::Thorn || g == GeneId::Reverse || g == GeneId::Mutant) continue;
        const auto idx = static_cast<usize>(g);
        if (idx >= kDragonGeneCount) continue;
        for (usize j = 0u; j < kDragonAffinityCount; ++j) {
            totals.values[j] += m_genes[idx].affinities[j];
        }
    }
    for (usize i = 0u; i < count; ++i) {
        if (genes[i] != GeneId::Reverse) continue;
        for (usize j = 0u; j < 10u; ++j) totals.values[j] *= -1;
    }
    for (usize i = 0u; i < count; ++i) {
        if (genes[i] != GeneId::Thorn) continue;
        for (usize j = 0u; j < kDragonAffinityCount; ++j) totals.values[j] *= 2;
    }
    if (rng != nullptr) {
        for (usize i = 0u; i < count; ++i) {
            if (genes[i] != GeneId::Mutant) continue;
            for (usize j = 0u; j < kDragonAffinityCount; ++j) {
                const bool mutate = (totals.values[j] == 0) ? (rng->Range(0u, 9u) == 0u) : (rng->Range(0u, 1u) != 0u);
                if (mutate) totals.values[j] += (rng->Range(0u, 1u) != 0u) ? 1 : -1;
            }
        }
    }
    return totals;
}

Opt<DragonSpliceId> DragonSystem::MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                   u8& out_palette) const noexcept {
    if (!HasGene(genes, GeneId::Fusion) || living_other_char_ids.size() < 2u) return std::nullopt;
    const u8 a = living_other_char_ids[0];
    const u8 b = living_other_char_ids[1];
    if (const auto hit = TryFusionPair(a, b, genes, out_palette)) return hit;
    return TryFusionPair(b, a, genes, out_palette);
}

Opt<DragonSpliceId> DragonSystem::MatchRecipeRow(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                 u8& out_palette, bool& out_fusion) const noexcept {
    out_fusion = false;
    for (usize row_idx = 0u; row_idx < kRecipeRows.size(); ++row_idx) {
        if (row_idx == 6u) {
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
    out.multipliers_tenths[0] = def.multipliers_tenths[0] + AffinityStatBonus(aff.values[kAffinityHpCol]);
    out.multipliers_tenths[1] = def.multipliers_tenths[1] + AffinityStatBonus(aff.values[kAffinityPowerCol]);
    out.multipliers_tenths[2] = def.multipliers_tenths[2] + AffinityStatBonus(aff.values[kAffinityDefenseCol]);
    out.multipliers_tenths[3] = def.multipliers_tenths[3] + AffinityStatBonus(aff.values[kAffinitySpeedCol]);
    out.multipliers_tenths[4] = def.multipliers_tenths[4] + AffinityStatBonus(aff.values[kAffinityIntelCol]);

    u8 positive_elements = 0u;
    u8 palette = 0u;
    for (usize i = 0u; i < kAffinityElementCount; ++i) {
        out.resistances[i] = AffinityResistRank(0u, aff.values[i]);
        if (aff.values[i] > 0) {
            palette = static_cast<u8>(i + 1u);
            ++positive_elements;
        }
    }
    out.palette_id = positive_elements >= 2u ? 6u : palette;
    out.resistances[5] = 5u;
    out.resistances[6] = 2u;
    out.resistances[7] = 2u;
    out.resistances[8] = 2u;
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
    base.agility = ScaleStatByTenths(ref.agility, result.multipliers_tenths[3], 1, vanilla_caps);
    base.intelligence = ScaleStatByTenths(ref.intelligence, result.multipliers_tenths[4], 1, vanilla_caps);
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
                                             const sim::RulePipelineRegistry* rules) const {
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

bool DragonSystem::RevertDragonForm(entt::registry& reg, entt::entity actor, sim::EventBus* bus) const {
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

bool DragonSystem::EnterWeretiger(entt::registry& reg, entt::entity actor, bool vanilla_caps,
                                  sim::EventBus* bus) const {
    if (actor == entt::null || !reg.valid(actor)) return false;
    auto& base = reg.get_or_emplace<systems::BaseAttributes>(actor);
    auto& saved = reg.get_or_emplace<WeretigerSavedState>(actor);
    if (!saved.active) saved.original_base = base;
    saved.active = true;
    saved.berserk = true;

    // Rei Weretiger significantly raises Attack/Agility/Defense and goes berserk until reverted.
    base.power = ScaleStatByTenths(saved.original_base.power, 20, 1, vanilla_caps);
    base.defense = ScaleStatByTenths(saved.original_base.defense, 15, 1, vanilla_caps);
    base.agility = ScaleStatByTenths(saved.original_base.agility, 15, 1, vanilla_caps);

    auto& form = reg.get_or_emplace<DragonForm>(actor);
    form.weretiger = true;
    form.active = true;

    systems::MarkStatsDirty(reg, actor);
    (void)systems::ResolveDirtyStats(reg);
    if (bus != nullptr) {
        bus->Emit<DragonTransformed>(DragonTransformed{.actor = actor, .form_id = 0x64u, .active = true});
    }
    return true;
}

bool DragonSystem::RevertWeretiger(entt::registry& reg, entt::entity actor, sim::EventBus* bus) const {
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
        bus->Emit<DragonTransformed>(DragonTransformed{.actor = actor, .form_id = 0x64u, .active = false});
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
