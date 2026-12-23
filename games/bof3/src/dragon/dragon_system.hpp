#pragma once

// All 18 Dragon Genes, 25 gene splices (including Kaiser controlled/berserk and party fusion),
// 19 plchar field party-program descriptors, AP drain upkeep, and Rei Weretiger transform.

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rng_modes.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <span>

namespace bof3 {

inline constexpr usize kDragonGeneCount = 18u;
inline constexpr usize kDragonAffinityCount = 14u;
inline constexpr usize kDragonBaseFormCount = 4u;
inline constexpr usize kDragonSpecialFormCount = 21u;
inline constexpr usize kDragonSpliceCount = kDragonBaseFormCount + kDragonSpecialFormCount;
inline constexpr usize kDragonRecipeCount = 11u;
inline constexpr usize kDragonMaxGenes = 3u;
inline constexpr usize kDragonStatCount = 5u;
inline constexpr usize kDragonResistCount = 9u;
inline constexpr usize kDragonMaxAbilities = 8u;
inline constexpr usize kPlCharProgramCount = 19u;
inline constexpr u8 kGeneEmptySlot = 0xFFu;

// Verified against bof3-decomp origin/enhanced:include/game/gene.h.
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

// All 25 splice rows matching g_DragonBaseStats (0..3) and g_DragonFormStats (4..24).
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
    std::array<u8, kDragonStatCount> multipliers_tenths{}; // e.g. 30 => 3.0x
    std::array<u8, kDragonResistCount> resistances{};
    std::array<u8, kDragonMaxAbilities> abilities{};
    u8 ability_count = 0u;
    u8 palette_id = 0u;
    bool is_kaiser = false;
    bool controlled = true;
    bool berserk = false;
    bool requires_party_fusion = false;
};

inline constexpr usize kPlCharPartySize = 3u;

// Verified against bof3-decomp origin/enhanced:src/overlays/plchar/plp*.
// In retail BOF3, the 19 plp* overlays select the active field trio by CHAR_ID_*.
struct PlCharProgram {
    StrView overlay_id{};
    std::array<u8, kPlCharPartySize> party_char_ids{};
    bool has_adult_ryu = false;
    bool has_adult_nina = false;
    bool uses_garr_field_task = false;
    bool teepo_route = false;
};

struct DragonAffinityTotals {
    std::array<i32, kDragonAffinityCount> values{};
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

struct DragonSavedState {
    systems::BaseAttributes original_base{};
    ElementalAffinity original_affinity{};
    u32 active_splice_id = 0u;
    u16 ap_per_turn = 0u;
    bool active = false;
    bool berserk = false;
    bool controlled = true;
};

struct WeretigerSavedState {
    systems::BaseAttributes original_base{};
    bool active = false;
    bool berserk = false;
};

struct DragonUpkeepOutcome {
    bool drained = false;
    bool reverted = false;
    i64 ap_spent = 0;
    i64 remaining_ap = 0;
};

struct BerserkTargetCandidate {
    entt::entity entity = entt::null;
    bool is_ally = false;
    bool alive = true;
};

class DragonSystem {
public:
    DragonSystem();

    // Hydrates localized display names, AP costs, multipliers, resistances, and skill lists from catalog.
    void HydrateFromCatalog(const sim::PrototypeDb& catalog);

    [[nodiscard]] const DragonGeneDef& Gene(GeneId id) const noexcept;
    [[nodiscard]] const DragonSpliceDef& Splice(DragonSpliceId id) const noexcept;
    [[nodiscard]] Span<const DragonGeneDef> Genes() const noexcept { return m_genes; }
    [[nodiscard]] Span<const DragonSpliceDef> Splices() const noexcept { return m_splices; }
    [[nodiscard]] Span<const PlCharProgram> PlCharPrograms() const noexcept { return m_plchar_programs; }
    [[nodiscard]] const PlCharProgram* FindPlCharProgram(u8 c0, u8 c1, u8 c2) const noexcept;

    [[nodiscard]] u16 ComputeGeneApCost(Span<const GeneId> genes) const noexcept;
    [[nodiscard]] DragonAffinityTotals ComputeAffinities(Span<const GeneId> genes,
                                                         sim::DeterministicRng* rng = nullptr) const noexcept;

    // Resolves 1..3 Dragon Genes into one of the 25 authentic splices (including Kaiser controlled/berserk
    // and 3-member party fusion when Fusion gene is present).
    [[nodiscard]] DragonSpliceResult ResolveSplice(Span<const GeneId> genes, Span<const u8> living_other_char_ids = {},
                                                   sim::DeterministicRng* rng = nullptr) const noexcept;

    // Applies Accession transformation to `actor`, saving original stats, updating DragonForm and
    // ElementalAffinity, marking stats dirty, and emitting DragonTransformed on `bus`.
    DragonSpliceResult EnterDragonForm(entt::registry& reg, entt::entity actor, Span<const GeneId> genes,
                                       Span<const u8> living_other_char_ids = {}, sim::DeterministicRng* rng = nullptr,
                                       bool vanilla_caps = false, sim::EventBus* bus = nullptr) const;

    // Deducts AP per turn while transformed; automatically reverts when AP is insufficient.
    static DragonUpkeepOutcome StepUpkeep(entt::registry& reg, entt::entity actor, sim::EventBus* bus = nullptr,
                                          const sim::RulePipelineRegistry* rules = nullptr);

    // Restores original base stats and elemental resistances and emits DragonTransformed(active=false).
    static bool RevertDragonForm(entt::registry& reg, entt::entity actor, sim::EventBus* bus = nullptr);

    // Rei Weretiger transform: boosts physical power/agility/defense and enables berserk targeting.
    static bool EnterWeretiger(entt::registry& reg, entt::entity actor, bool vanilla_caps = false,
                               sim::EventBus* bus = nullptr);
    static bool RevertWeretiger(entt::registry& reg, entt::entity actor, sim::EventBus* bus = nullptr);

    // Authentic BOF3 berserk target pick across all living combatants (allies and enemies).
    [[nodiscard]] static entt::entity SelectBerserkTarget(Span<const BerserkTargetCandidate> candidates,
                                                          sim::DeterministicRng& rng) noexcept;

private:
    [[nodiscard]] static Opt<DragonSpliceId> MatchRecipeRow(Span<const GeneId> genes,
                                                            Span<const u8> living_other_char_ids, u8& out_palette,
                                                            bool& out_fusion) noexcept;
    [[nodiscard]] static Opt<DragonSpliceId>
    MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids, u8& out_palette) noexcept;
    void PopulateFromSpecialRow(DragonSpliceResult& out, DragonSpliceId id) const noexcept;
    void PopulateFromAffinity(DragonSpliceResult& out, Span<const GeneId> genes,
                              sim::DeterministicRng* rng) const noexcept;

    std::array<DragonGeneDef, kDragonGeneCount> m_genes{};
    std::array<DragonSpliceDef, kDragonSpliceCount> m_splices{};
    std::array<PlCharProgram, kPlCharProgramCount> m_plchar_programs{};
};

} // namespace bof3
