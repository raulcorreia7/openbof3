#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/party.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3::party {
namespace {

using ::core::f64;
using ::core::literals::operator""_id;

constexpr usize kDragonRecipeCount = 11u;
constexpr usize kAffinityDragonCol = 10u;
constexpr usize kAffinityWarriorCol = 11u;
constexpr usize kAffinityBehemothCol = 13u;
constexpr usize kAffinityHpCol = 5u;
constexpr usize kAffinityPowerCol = 6u;
constexpr usize kAffinityDefenseCol = 7u;
constexpr usize kAffinitySpeedCol = 8u;
constexpr usize kAffinityIntelCol = 9u;
constexpr u8 kCharNinaYoung = 1u;
constexpr u8 kCharGarr = 2u;
constexpr u8 kCharRei = 4u;
constexpr u8 kCharMomo = 5u;
constexpr u8 kCharPeco = 6u;
constexpr u8 kCharNinaAdult = 8u;
constexpr u32 kMutantZeroRollMax = 9u;
constexpr i32 kAffinityBonusBias = 2;
constexpr i32 kAffinityBonusMaxIndex = 4;
constexpr i64 kTenthsDivisor = 10;
constexpr f64 kTenthsScale = 10.0;
constexpr i64 kMaxMultiplierByte = 255;
constexpr usize kStatMultHpIdx = 0u;
constexpr usize kStatMultPwrIdx = 1u;
constexpr usize kStatMultDefIdx = 2u;
constexpr usize kStatMultAglIdx = 3u;
constexpr usize kStatMultIntIdx = 4u;
constexpr std::array<i8, 5u> kAffinityStatBonuses{-5, -2, 0, 3, 6};
constexpr std::array<u8, kDragonResistCount> kNeutralResists{2, 2, 2, 2, 2, 5, 2, 2, 2};
constexpr std::array<i8, kDragonAffinityCount> kZeroAffinities{};

struct RecipeRow {
    std::array<u8, kDragonMaxGenes> genes{};
    DragonSpliceId splice = DragonSpliceId::Whelp;
    u8 palette = 0u;
};

constexpr std::array<RecipeRow, kDragonRecipeCount> kRecipeRows{{
    {{std::to_underlying(GeneId::Infinity), std::to_underlying(GeneId::Trance), std::to_underlying(GeneId::Radiance)},
     DragonSpliceId::TrueKaiser,
     0x00u},
    {{std::to_underlying(GeneId::Flame), std::to_underlying(GeneId::Frost), std::to_underlying(GeneId::Thunder)},
     DragonSpliceId::Trygon,
     0x07u},
    {{std::to_underlying(GeneId::Miracle), std::to_underlying(GeneId::Reverse), std::to_underlying(GeneId::Thorn)},
     DragonSpliceId::Wildfire,
     0x07u},
    {{std::to_underlying(GeneId::Infinity), std::to_underlying(GeneId::Failure), kGeneEmptySlot},
     DragonSpliceId::FailureKaiser,
     0x00u},
    {{std::to_underlying(GeneId::Infinity), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::BerserkKaiser, 0x00u},
    {{std::to_underlying(GeneId::Failure), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::FailureWhelp, 0x00u},
    {{std::to_underlying(GeneId::Fusion), kGeneEmptySlot, kGeneEmptySlot}, DragonSpliceId::Hybrid, 0x00u},
    {{std::to_underlying(GeneId::Shadow), std::to_underlying(GeneId::Trance), kGeneEmptySlot},
     DragonSpliceId::Tiamat,
     0x00u},
    {{std::to_underlying(GeneId::Force), std::to_underlying(GeneId::Trance), kGeneEmptySlot},
     DragonSpliceId::Myrmidon,
     0x07u},
    {{std::to_underlying(GeneId::Miracle), std::to_underlying(GeneId::Unknown), kGeneEmptySlot},
     DragonSpliceId::Mammoth,
     0x07u},
    {{std::to_underlying(GeneId::Mutant), std::to_underlying(GeneId::Unknown), kGeneEmptySlot},
     DragonSpliceId::Pygmy,
     0x00u},
}};

struct DragonGeneSeed {
    GeneId id = GeneId::Flame;
    StrView slug{};
    u16 ap_cost = 0u;
    std::array<i8, kDragonAffinityCount> affinities{};
};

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

[[nodiscard]] bool HasGene(Span<const GeneId> genes, GeneId target) noexcept {
    return std::ranges::any_of(genes, [target](GeneId g) { return g == target; });
}

[[nodiscard]] bool HasChar(Span<const u8> chars, u8 id) noexcept {
    return std::ranges::any_of(chars, [id](u8 c) { return c == id; });
}

[[nodiscard]] i64 ScaleStatByTenths(i64 base, i32 tenths, sim::RulePipelineRegistry* rules, ::core::FrameArena* arena,
                                    ::core::StrID stat_tag, CharacterId actor) {
    f64 effective_tenths = static_cast<f64>(tenths);
    if (rules != nullptr && arena != nullptr) {
        const auto res =
            core::EvaluateArenaRule(*rules, *arena, "dragon.stat_mult"_id, effective_tenths, stat_tag, {}, actor.Raw());
        effective_tenths = res.value;
    }
    const i64 scaled = static_cast<i64>(std::llround((static_cast<f64>(base) * effective_tenths) / kTenthsDivisor));
    return std::max<i64>(1, scaled);
}

std::array<DragonGeneDef, kDragonGeneCount> BuildDefaultGenes() {
    std::array<DragonGeneDef, kDragonGeneCount> out{};
    for (usize i = 0u; i < kDragonGeneCount; ++i) {
        const DragonGeneSeed& s = kRetailGenes[i];
        out[i] = DragonGeneDef{.id = s.id, .slug = s.slug, .ap_cost = s.ap_cost, .affinities = s.affinities};
    }
    return out;
}

std::array<DragonSpliceDef, kDragonSpliceCount> BuildDefaultSplices() {
    std::array<DragonSpliceDef, kDragonSpliceCount> out{};
    for (usize i = 0u; i < kDragonSpliceCount; ++i) {
        const DragonSpliceSeed& s = kRetailSplices[i];
        out[i] = DragonSpliceDef{
            .id = s.id,
            .slug = s.slug,
            .multipliers_tenths = s.multipliers_tenths,
            .resistances = s.resistances,
            .abilities = s.abilities,
            .ability_count = s.ability_count,
            .palette_id = s.palette_id,
            .is_kaiser = s.is_kaiser,
            .controlled = s.controlled,
            .berserk = s.berserk,
            .requires_party_fusion = s.requires_party_fusion,
        };
    }
    return out;
}

} // namespace

DragonCatalog::DragonCatalog() : m_genes(BuildDefaultGenes()), m_splices(BuildDefaultSplices()) {}

DragonCatalog::DragonCatalog(const core::CatalogView& catalog)
    : m_genes(BuildDefaultGenes()), m_splices(BuildDefaultSplices()) {
    HydrateFromCatalog(catalog);
}

void DragonCatalog::HydrateFromCatalog(const core::CatalogView& catalog) {
    for (DragonGeneDef& gene : m_genes) {
        const auto* rec = catalog.FindDragonGene(gene.slug);
        if (rec == nullptr) continue;
        const StrView name = core::CatalogView::ReadStr(*rec, "name");
        if (!name.empty()) gene.name = Str{name};
        gene.ap_cost = static_cast<u16>(core::CatalogView::ReadU32(*rec, "ap_cost", gene.ap_cost));
    }
    for (DragonSpliceDef& splice : m_splices) {
        const auto* rec = catalog.FindDragonSplice(splice.slug);
        if (rec == nullptr) continue;
        const StrView name = core::CatalogView::ReadStr(*rec, "name");
        if (!name.empty()) splice.name = Str{name};
        static constexpr std::array<StrView, kDragonStatCount> kMultKeys{
            "hp_mult", "pwr_mult", "def_mult", "agl_mult", "int_mult",
        };
        for (usize i = 0u; i < kDragonStatCount; ++i) {
            if (rec->numbers.contains(Str{kMultKeys[i]})) {
                const f64 val = core::CatalogView::ReadF64(
                    *rec, kMultKeys[i], static_cast<f64>(splice.multipliers_tenths[i]) / kTenthsScale);
                splice.multipliers_tenths[i] =
                    ::core::ClampTo<u8>(std::llround(val * kTenthsScale), i64{0}, i64{kMaxMultiplierByte});
            }
        }
    }
}

const DragonGeneDef& DragonCatalog::Gene(GeneId id) const noexcept {
    const auto idx = static_cast<usize>(id);
    return m_genes[idx < kDragonGeneCount ? idx : 0u];
}

const DragonSpliceDef& DragonCatalog::Splice(DragonSpliceId id) const noexcept {
    const auto idx = static_cast<usize>(id);
    return m_splices[idx < kDragonSpliceCount ? idx : 0u];
}

u16 DragonCatalog::ComputeGeneApCost(Span<const GeneId> genes) const noexcept {
    u32 total = 0u;
    const usize limit = std::min(genes.size(), kDragonMaxGenes);
    for (usize i = 0u; i < limit; ++i) {
        if (genes[i] == GeneId::Empty) continue;
        total += Gene(genes[i]).ap_cost;
    }
    return static_cast<u16>(total);
}

namespace {

[[nodiscard]] DragonSpliceId SelectFusionSplice(bool has_nina, bool has_garr, bool has_rei, bool has_momo,
                                                bool has_peco, bool plus) noexcept {
    if (has_garr && has_momo) return plus ? DragonSpliceId::FusionGarrMomoPlus : DragonSpliceId::FusionGarrMomo;
    if (has_peco) return plus ? DragonSpliceId::FusionPecoB : DragonSpliceId::FusionPecoA;
    if (has_nina && has_garr) return plus ? DragonSpliceId::FusionNinaGarrPlus : DragonSpliceId::FusionNinaGarr;
    if (has_rei) return plus ? DragonSpliceId::FusionReiPlus : DragonSpliceId::FusionRei;
    if (has_momo) return plus ? DragonSpliceId::FusionMomoPlus : DragonSpliceId::FusionMomo;
    return DragonSpliceId::Hybrid;
}

} // namespace

Opt<DragonSpliceId> DragonCatalog::MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                    u8& out_palette) noexcept {
    if (living_other_char_ids.size() < 2u) return {};
    const bool plus = genes.size() >= 2u && !HasGene(genes, GeneId::Failure);
    const bool has_nina =
        HasChar(living_other_char_ids, kCharNinaYoung) || HasChar(living_other_char_ids, kCharNinaAdult);
    out_palette = plus ? 1u : 0u;
    return SelectFusionSplice(has_nina, HasChar(living_other_char_ids, kCharGarr),
                              HasChar(living_other_char_ids, kCharRei), HasChar(living_other_char_ids, kCharMomo),
                              HasChar(living_other_char_ids, kCharPeco), plus);
}

Opt<DragonSpliceId> DragonCatalog::MatchRecipe(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                               u8& out_palette, bool& out_fusion) noexcept {
    for (const RecipeRow& row : kRecipeRows) {
        bool all_present = true;
        for (const u8 req : row.genes) {
            if (req == kGeneEmptySlot) continue;
            if (!HasGene(genes, static_cast<GeneId>(req))) {
                all_present = false;
                break;
            }
        }
        if (!all_present) continue;
        if (row.splice == DragonSpliceId::Hybrid) {
            out_fusion = true;
            if (const auto fused = MatchPartyFusion(genes, living_other_char_ids, out_palette)) {
                return fused;
            }
            out_palette = row.palette;
            return DragonSpliceId::Hybrid;
        }
        out_palette = row.palette;
        return row.splice;
    }
    return {};
}

void DragonCatalog::PopulateFromSpecial(DragonSpliceResult& out, DragonSpliceId id) const noexcept {
    const DragonSpliceDef& def = Splice(id);
    out.form = def.id;
    out.palette_id = def.palette_id;
    for (usize i = 0u; i < kDragonStatCount; ++i) {
        out.multipliers_tenths[i] = static_cast<i32>(def.multipliers_tenths[i]);
    }
    out.resistances = def.resistances;
    out.abilities = def.abilities;
    out.ability_count = def.ability_count;
    out.is_kaiser = def.is_kaiser;
    out.controlled = def.controlled;
    out.berserk = def.berserk;
}

void DragonCatalog::PopulateFromAffinity(DragonSpliceResult& out, Span<const GeneId> genes,
                                         core::GameRand* rng) const noexcept {
    std::array<i32, kDragonAffinityCount> totals{};
    const usize limit = std::min(genes.size(), kDragonMaxGenes);
    for (usize i = 0u; i < limit; ++i) {
        if (genes[i] == GeneId::Empty) continue;
        const auto& row = Gene(genes[i]).affinities;
        for (usize col = 0u; col < kDragonAffinityCount; ++col) {
            totals[col] += row[col];
        }
    }
    if (HasGene(genes, GeneId::Mutant) && rng != nullptr) {
        if (rng->Range(0u, kMutantZeroRollMax) == 0u) {
            totals.fill(0);
        }
    }

    DragonSpliceId base_form = DragonSpliceId::Whelp;
    if (totals[kAffinityBehemothCol] >= 1) {
        base_form = DragonSpliceId::Behemoth;
    } else if (totals[kAffinityWarriorCol] >= 1) {
        base_form = DragonSpliceId::Warrior;
    } else if (totals[kAffinityDragonCol] >= 2) {
        base_form = DragonSpliceId::Elder;
    }

    PopulateFromSpecial(out, base_form);
    const std::array<usize, kDragonStatCount> cols{
        kAffinityHpCol, kAffinityPowerCol, kAffinityDefenseCol, kAffinitySpeedCol, kAffinityIntelCol,
    };
    for (usize i = 0u; i < kDragonStatCount; ++i) {
        const auto idx =
            static_cast<usize>(std::clamp(totals[cols[i]] + kAffinityBonusBias, 0, kAffinityBonusMaxIndex));
        out.multipliers_tenths[i] = std::max(1, out.multipliers_tenths[i] + kAffinityStatBonuses[idx]);
    }
}

DragonSpliceResult DragonCatalog::ResolveSplice(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                core::GameRand* rng) const noexcept {
    DragonSpliceResult out{};
    const usize limit = std::min(genes.size(), kDragonMaxGenes);
    for (usize i = 0u; i < limit; ++i) {
        if (genes[i] == GeneId::Empty) continue;
        out.genes[out.gene_count++] = static_cast<u8>(genes[i]);
    }
    out.total_ap_cost = ComputeGeneApCost(genes);

    u8 palette = 0u;
    bool used_fusion = false;
    if (const auto recipe = MatchRecipe(genes, living_other_char_ids, palette, used_fusion)) {
        PopulateFromSpecial(out, *recipe);
        out.palette_id = palette;
        out.used_party_fusion = used_fusion;
        return out;
    }
    PopulateFromAffinity(out, genes, rng);
    return out;
}

DragonSpliceResult DragonCatalog::Transform(Character& actor, Span<const GeneId> genes,
                                            Span<const u8> living_other_char_ids, core::GameRand* rng,
                                            sim::RulePipelineRegistry* rules, ::core::FrameArena* arena,
                                            CharacterId actor_id) const {
    const DragonSpliceResult res = ResolveSplice(genes, living_other_char_ids, rng);

    auto& base = actor.base;
    auto& state = actor.active_dragon;
    if (!state.active) {
        state.saved_base = PartyBaseStats::FromBase(base);
    }

    base.max_hp = ScaleStatByTenths(state.saved_base.max_hp, res.multipliers_tenths[kStatMultHpIdx], rules, arena,
                                    "hp"_id, actor_id);
    base.power = ScaleStatByTenths(state.saved_base.power, res.multipliers_tenths[kStatMultPwrIdx], rules, arena,
                                   "power"_id, actor_id);
    base.defense = ScaleStatByTenths(state.saved_base.defense, res.multipliers_tenths[kStatMultDefIdx], rules, arena,
                                     "defense"_id, actor_id);
    base.agility = ScaleStatByTenths(state.saved_base.agility, res.multipliers_tenths[kStatMultAglIdx], rules, arena,
                                     "agility"_id, actor_id);
    base.intelligence = ScaleStatByTenths(state.saved_base.intelligence, res.multipliers_tenths[kStatMultIntIdx], rules,
                                          arena, "intelligence"_id, actor_id);

    state.form = res.form;
    state.ap_per_turn = res.total_ap_cost;
    state.active = true;
    state.controlled = res.controlled;
    state.berserk = res.berserk;
    actor.dirty_stats = true;
    return res;
}

DragonSpliceResult DragonCatalog::Transform(PartyRoster& roster, CharacterId actor, Span<const GeneId> genes,
                                            Span<const u8> living_other_char_ids, core::GameRand* rng,
                                            sim::RulePipelineRegistry* rules, ::core::FrameArena* arena) const {
    auto* c = roster.Find(actor);
    if (c == nullptr) return ResolveSplice(genes, living_other_char_ids, rng);
    return Transform(*c, genes, living_other_char_ids, rng, rules, arena, actor);
}

DragonUpkeepResult DragonCatalog::StepUpkeep(Character& actor, i64& current_ap, sim::RulePipelineRegistry* rules,
                                             ::core::FrameArena* arena, CharacterId actor_id) {
    DragonUpkeepResult out{.remaining_ap = current_ap};
    auto& state = actor.active_dragon;
    if (!state.active) return out;

    i64 cost = static_cast<i64>(state.ap_per_turn);
    if (rules != nullptr && arena != nullptr) {
        const auto res = core::EvaluateArenaRule(*rules, *arena, "dragon.ap_drain"_id, static_cast<f64>(cost), {}, {},
                                                 actor_id.Raw());
        cost = std::max<i64>(0, static_cast<i64>(std::llround(res.value)));
    }

    if (current_ap < cost) {
        (void)Revert(actor);
        out.reverted = true;
        out.remaining_ap = current_ap;
        return out;
    }

    current_ap -= cost;
    out.drained = true;
    out.ap_spent = cost;
    out.remaining_ap = current_ap;
    return out;
}

DragonUpkeepResult DragonCatalog::StepUpkeep(PartyRoster& roster, CharacterId actor, i64& current_ap,
                                             sim::RulePipelineRegistry* rules, ::core::FrameArena* arena) {
    auto* c = roster.Find(actor);
    if (c == nullptr) return DragonUpkeepResult{.remaining_ap = current_ap};
    return StepUpkeep(*c, current_ap, rules, arena, actor);
}

bool DragonCatalog::Revert(Character& actor) noexcept {
    auto& state = actor.active_dragon;
    if (!state.active) return false;
    state.saved_base.ApplyTo(actor.base);
    state.active = false;
    state.berserk = false;
    state.controlled = true;
    state.ap_per_turn = 0u;
    actor.dirty_stats = true;
    return true;
}

bool DragonCatalog::Revert(PartyRoster& roster, CharacterId actor) noexcept {
    auto* c = roster.Find(actor);
    return c != nullptr ? Revert(*c) : false;
}

} // namespace bof3::party
