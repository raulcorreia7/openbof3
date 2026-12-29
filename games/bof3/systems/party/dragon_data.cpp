#include <bof3/systems/party/dragon.hpp>

#include <array>

namespace bof3::party::internal {
namespace {

constexpr std::array<u8, kDragonResistCount> kNeutralResists{2, 2, 2, 2, 2, 5, 2, 2, 2};
constexpr std::array<u8, kDragonResistCount> kKaiserResists{5, 5, 5, 5, 5, 5, 6, 6, 6};
constexpr std::array<u8, kDragonResistCount> kFusionLightResists{2, 2, 2, 2, 6, 5, 2, 2, 2};
constexpr std::array<i8, kDragonAffinityCount> kZeroAffinities{};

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
    std::array<u8, kDragonStatCount> mult{};
    std::array<u8, kDragonResistCount> resist{};
    std::array<u8, kDragonMaxAbilities> ab{};
    u8 ab_count = 0u;
    u8 palette = 0u;
    u8 flags = 0u; // bit0=kaiser, bit1=uncontrolled, bit2=berserk, bit3=fusion
};

constexpr u8 kFlagKaiser = 1u << 0u;
constexpr u8 kFlagUncontrolled = 1u << 1u;
constexpr u8 kFlagBerserk = 1u << 2u;
constexpr u8 kFlagFusion = 1u << 3u;

constexpr std::array<DragonSpliceSeed, kDragonSpliceCount> kRetailSplices{{
    {DragonSpliceId::Whelp, "whelp", {12, 13, 12, 12, 10}, kNeutralResists, {0x78, 0x08}, 2u, 0u, 0u},
    {DragonSpliceId::Elder, "elder", {18, 15, 15, 12, 10}, kNeutralResists, {0x79, 0x0D}, 2u, 0u, 0u},
    {DragonSpliceId::Warrior, "warrior", {15, 20, 12, 15, 10}, kNeutralResists, {0x02, 0x13}, 2u, 0u, 0u},
    {DragonSpliceId::Behemoth, "behemoth", {30, 20, 20, 8, 10}, kNeutralResists, {0xE2, 0x0C, 0x0F}, 3u, 0u, 0u},
    {DragonSpliceId::TrueKaiser,
     "kaiser_controlled",
     {30, 25, 25, 15, 15},
     kKaiserResists,
     {0x83, 0x15, 0x36},
     3u,
     0u,
     kFlagKaiser},
    {DragonSpliceId::Trygon,
     "trygon",
     {22, 18, 18, 12, 10},
     {6, 6, 6, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x7B, 0x7C, 0x79, 0x0D},
     5u,
     7u,
     0u},
    {DragonSpliceId::Wildfire, "wildfire", {1, 25, 30, 20, 10}, {6, 6, 6, 6, 6, 3, 6, 6, 6}, {0x78, 0x0F}, 2u, 7u, 0u},
    {DragonSpliceId::FailureKaiser,
     "kaiser_failure",
     {12, 13, 12, 12, 10},
     kNeutralResists,
     {0x83, 0x15, 0x36},
     3u,
     0u,
     kFlagKaiser},
    {DragonSpliceId::BerserkKaiser,
     "kaiser_berserk",
     {30, 25, 25, 15, 15},
     kKaiserResists,
     {0x83, 0x36},
     2u,
     0u,
     kFlagKaiser | kFlagUncontrolled | kFlagBerserk},
    {DragonSpliceId::FailureWhelp, "whelp_failure", {10, 10, 10, 10, 10}, kNeutralResists, {0x78, 0x08}, 2u, 0u, 0u},
    {DragonSpliceId::Hybrid, "hybrid", {1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1, 1, 1, 1}, {}, 0u, 0u, kFlagFusion},
    {DragonSpliceId::Tiamat,
     "tiamat",
     {25, 18, 18, 10, 15},
     {2, 2, 2, 6, 2, 3, 6, 6, 6},
     {0x84, 0x7E, 0x33},
     3u,
     0u,
     0u},
    {DragonSpliceId::Myrmidon,
     "myrmidon",
     {18, 30, 12, 15, 10},
     kNeutralResists,
     {0x02, 0x13, 0x05, 0x04, 0x31, 0x1D, 0x9C, 0xDA},
     8u,
     7u,
     0u},
    {DragonSpliceId::Mammoth, "mammoth", {100, 20, 0, 5, 10}, kNeutralResists, {0x12, 0xE3}, 2u, 7u, 0u},
    {DragonSpliceId::Pygmy, "pygmy", {10, 1, 1, 30, 30}, kNeutralResists, {0x79, 0x0D, 0xDB}, 3u, 0u, 0u},
    {DragonSpliceId::FusionGarrMomo,
     "hybrid_0",
     {12, 12, 10, 15, 25},
     kFusionLightResists,
     {0x65, 0x62, 0x5D, 0x60, 0xE1},
     5u,
     0u,
     kFlagFusion},
    {DragonSpliceId::FusionGarrMomoPlus,
     "hybrid_1",
     {12, 12, 10, 15, 30},
     kFusionLightResists,
     {0x65, 0x62, 0x5D, 0x60, 0x68, 0x63, 0xE1},
     7u,
     1u,
     kFlagFusion},
    {DragonSpliceId::FusionPecoA,
     "hybrid_2",
     {25, 15, 15, 8, 10},
     kNeutralResists,
     {0x30, 0x33, 0x79, 0xDC},
     4u,
     0u,
     kFlagFusion},
    {DragonSpliceId::FusionPecoB,
     "hybrid_3",
     {25, 15, 15, 8, 10},
     kNeutralResists,
     {0x30, 0x33, 0x79, 0xDD},
     4u,
     1u,
     kFlagFusion},
    {DragonSpliceId::FusionNinaGarr,
     "hybrid_4",
     {20, 18, 18, 8, 10},
     {6, 1, 2, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x85, 0x5D},
     3u,
     0u,
     kFlagFusion},
    {DragonSpliceId::FusionNinaGarrPlus,
     "hybrid_5",
     {25, 20, 20, 8, 10},
     {7, 2, 2, 2, 2, 5, 2, 2, 2},
     {0x7A, 0x85, 0x5D},
     3u,
     1u,
     kFlagFusion},
    {DragonSpliceId::FusionRei,
     "hybrid_6",
     {15, 15, 12, 20, 10},
     kNeutralResists,
     {0xAB, 0x79, 0xDF},
     3u,
     0u,
     kFlagFusion},
    {DragonSpliceId::FusionReiPlus,
     "hybrid_7",
     {15, 15, 12, 20, 10},
     kNeutralResists,
     {0xAB, 0x79, 0xE0},
     3u,
     1u,
     kFlagFusion},
    {DragonSpliceId::FusionMomo,
     "hybrid_8",
     {15, 15, 12, 10, 25},
     kNeutralResists,
     {0x54, 0x52, 0x55, 0x48, 0x73, 0xDE},
     6u,
     0u,
     kFlagFusion},
    {DragonSpliceId::FusionMomoPlus,
     "hybrid_9",
     {15, 15, 12, 10, 30},
     kNeutralResists,
     {0x54, 0x52, 0x55, 0x48, 0x73, 0x49, 0x6E, 0xDE},
     8u,
     1u,
     kFlagFusion},
}};

} // namespace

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
            .multipliers_tenths = s.mult,
            .resistances = s.resist,
            .abilities = s.ab,
            .ability_count = s.ab_count,
            .palette_id = s.palette,
            .is_kaiser = (s.flags & kFlagKaiser) != 0u,
            .controlled = (s.flags & kFlagUncontrolled) == 0u,
            .berserk = (s.flags & kFlagBerserk) != 0u,
            .requires_party_fusion = (s.flags & kFlagFusion) != 0u,
        };
    }
    return out;
}

} // namespace bof3::party::internal
