#pragma once

// All 18 Dragon Genes and 25 retail splice forms (Whelp, Elder, Warrior, Behemoth,
// TrueKaiser, BerserkKaiser, Trygon, Wildfire, Tiamat, Myrmidon, Mammoth, Pygmy, and
// 10 party fusions), hydrated from GameContent::catalog via CatalogView.

#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace bof3::party {

struct Character;
struct PartyRoster;

using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kDragonGeneCount = 18u;
inline constexpr usize kDragonAffinityCount = 14u;
inline constexpr usize kDragonBaseFormCount = 4u;
inline constexpr usize kDragonSpecialFormCount = 21u;
inline constexpr usize kDragonSpliceCount = kDragonBaseFormCount + kDragonSpecialFormCount;
inline constexpr usize kDragonMaxGenes = 3u;
inline constexpr usize kDragonStatCount = 5u;
inline constexpr usize kDragonResistCount = 9u;
inline constexpr usize kDragonMaxAbilities = 8u;
inline constexpr u8 kGeneEmptySlot = 0xFFu;

enum class GeneId : u8 {
    Flame = 0,
    Frost = 1,
    Thunder = 2,
    Shadow = 3,
    Radiance = 4,
    Force = 5,
    Defender = 6,
    Eldritch = 7,
    Miracle = 8,
    Gross = 9,
    Thorn = 10,
    Reverse = 11,
    Mutant = 12,
    Unknown = 13,
    Trance = 14,
    Failure = 15,
    Fusion = 16,
    Infinity = 17,
    Empty = kGeneEmptySlot,
};

enum class DragonSpliceId : u8 {
    Whelp = 0,
    Elder = 1,
    Warrior = 2,
    Behemoth = 3,
    TrueKaiser = 4,
    Trygon = 5,
    Wildfire = 6,
    FailureKaiser = 7,
    BerserkKaiser = 8,
    FailureWhelp = 9,
    Hybrid = 10,
    Tiamat = 11,
    Myrmidon = 12,
    Mammoth = 13,
    Pygmy = 14,
    FusionGarrMomo = 15,
    FusionGarrMomoPlus = 16,
    FusionPecoA = 17,
    FusionPecoB = 18,
    FusionNinaGarr = 19,
    FusionNinaGarrPlus = 20,
    FusionRei = 21,
    FusionReiPlus = 22,
    FusionMomo = 23,
    FusionMomoPlus = 24,
};

struct DragonGeneDef {
    GeneId id = GeneId::Flame;
    StrView slug{};
    Str name{};
    u16 ap_cost = 0u;
    std::array<i8, kDragonAffinityCount> affinities{};
};

struct DragonSpliceDef {
    DragonSpliceId id = DragonSpliceId::Whelp;
    StrView slug{};
    Str name{};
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

struct DragonSpliceResult {
    DragonSpliceId form = DragonSpliceId::Whelp;
    u16 total_ap_cost = 0u;
    u8 palette_id = 0u;
    std::array<u8, kDragonMaxGenes> genes{kGeneEmptySlot, kGeneEmptySlot, kGeneEmptySlot};
    u8 gene_count = 0u;
    std::array<i32, kDragonStatCount> multipliers_tenths{};
    std::array<u8, kDragonResistCount> resistances{};
    std::array<u8, kDragonMaxAbilities> abilities{};
    u8 ability_count = 0u;
    bool is_kaiser = false;
    bool controlled = true;
    bool berserk = false;
    bool used_party_fusion = false;
};

struct ActiveDragonState {
    PartyBaseStats saved_base{};
    std::array<u8, kDragonResistCount> saved_resistances{2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u};
    std::array<u8, kDragonMaxAbilities> abilities{};
    u8 ability_count = 0u;
    u8 palette_id = 0u;
    DragonSpliceId form = DragonSpliceId::Whelp;
    u16 ap_per_turn = 0u;
    bool active = false;
    bool controlled = true;
    bool berserk = false;
};

struct DragonUpkeepResult {
    bool drained = false;
    bool reverted = false;
    i64 ap_spent = 0;
    i64 remaining_ap = 0;
};

class DragonCatalog {
public:
    DragonCatalog();
    explicit DragonCatalog(const core::CatalogView& catalog);

    void HydrateFromCatalog(const core::CatalogView& catalog);

    [[nodiscard]] const DragonGeneDef& Gene(GeneId id) const noexcept;
    [[nodiscard]] const DragonSpliceDef& Splice(DragonSpliceId id) const noexcept;
    [[nodiscard]] Span<const DragonGeneDef> Genes() const noexcept { return m_genes; }
    [[nodiscard]] Span<const DragonSpliceDef> Splices() const noexcept { return m_splices; }

    [[nodiscard]] u16 ComputeGeneApCost(Span<const GeneId> genes) const noexcept;

    [[nodiscard]] DragonSpliceResult ResolveSplice(Span<const GeneId> genes, Span<const u8> living_other_char_ids = {},
                                                   core::GameRand* rng = nullptr) const noexcept;

    DragonSpliceResult Transform(Character& actor, Span<const GeneId> genes, Span<const u8> living_other_char_ids = {},
                                 core::GameRand* rng = nullptr, sim::RulePipelineRegistry* rules = nullptr,
                                 ::core::FrameArena* arena = nullptr, CharacterId actor_id = kInvalidCharacterId) const;
    DragonSpliceResult Transform(PartyRoster& roster, CharacterId actor, Span<const GeneId> genes,
                                 Span<const u8> living_other_char_ids = {}, core::GameRand* rng = nullptr,
                                 sim::RulePipelineRegistry* rules = nullptr, ::core::FrameArena* arena = nullptr) const;

    static DragonUpkeepResult StepUpkeep(Character& actor, i64& current_ap, sim::RulePipelineRegistry* rules = nullptr,
                                         ::core::FrameArena* arena = nullptr,
                                         CharacterId actor_id = kInvalidCharacterId);
    static DragonUpkeepResult StepUpkeep(PartyRoster& roster, CharacterId actor, i64& current_ap,
                                         sim::RulePipelineRegistry* rules = nullptr,
                                         ::core::FrameArena* arena = nullptr);

    static bool Revert(Character& actor) noexcept;
    static bool Revert(PartyRoster& roster, CharacterId actor) noexcept;

private:
    [[nodiscard]] static Opt<DragonSpliceId> MatchRecipe(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                         u8& out_palette, bool& out_fusion) noexcept;
    [[nodiscard]] static Opt<DragonSpliceId>
    MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids, u8& out_palette) noexcept;
    void PopulateFromSpecial(DragonSpliceResult& out, DragonSpliceId id) const noexcept;
    void PopulateFromAffinity(DragonSpliceResult& out, Span<const GeneId> genes, core::GameRand* rng) const noexcept;

    std::array<DragonGeneDef, kDragonGeneCount> m_genes{};
    std::array<DragonSpliceDef, kDragonSpliceCount> m_splices{};
};

} // namespace bof3::party
