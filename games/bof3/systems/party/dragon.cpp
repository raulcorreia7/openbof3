#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/party.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace bof3::party {
namespace internal {

std::array<DragonGeneDef, kDragonGeneCount> BuildDefaultGenes();
std::array<DragonSpliceDef, kDragonSpliceCount> BuildDefaultSplices();

} // namespace internal

namespace {

using ::core::f64;
using ::core::literals::operator""_id;

constexpr usize kDragonRecipeCount = 11u;
constexpr usize kAffinityElementCount = 5u;
constexpr usize kAffinityFlameCol = 0u;
constexpr usize kAffinityFrostCol = 1u;
constexpr usize kAffinityThunderCol = 2u;
constexpr usize kAffinityShadowCol = 3u;
constexpr usize kAffinityRadianceCol = 4u;
constexpr usize kAffinityHpCol = 5u;
constexpr usize kAffinityPowerCol = 6u;
constexpr usize kAffinityDefenseCol = 7u;
constexpr usize kAffinitySpeedCol = 8u;
constexpr usize kAffinityIntelCol = 9u;
constexpr usize kAffinityDragonCol = 10u;
constexpr usize kAffinityWarriorCol = 11u;
constexpr usize kAffinityCounterCol = 12u;
constexpr usize kAffinityBehemothCol = 13u;
constexpr usize kAffinityReverseColLimit = 10u;
constexpr u8 kCharNinaChild = 1u;
constexpr u8 kCharRei = 2u;
constexpr u8 kCharMomo = 4u;
constexpr u8 kCharPeco = 5u;
constexpr u8 kCharGarr = 6u;
constexpr u8 kCharNinaAdult = 8u;
constexpr u8 kMultiElementPaletteId = 6u;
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
constexpr std::array<std::array<u8, 5u>, 3u> kAffinityResistTable{{
    {0u, 1u, 2u, 6u, 7u}, // Group 0: Fire, Frost, Electric
    {2u, 2u, 2u, 5u, 6u}, // Group 1: Status, Death (from Shadow col 3)
    {4u, 4u, 5u, 6u, 7u}, // Group 2: Holy (from Radiance col 4)
}};
constexpr usize kDragonComboCount = 15u;
constexpr std::array<std::array<u8, kDragonMaxGenes>, kDragonComboCount> kDragonComboAbilities{{
    {0x7Au, 0x85u, 0x00u}, // 0: Flame > 0
    {0x7Bu, 0x86u, 0x00u}, // 1: Frost > 0
    {0x7Cu, 0x87u, 0x00u}, // 2: Thunder > 0
    {0x7Eu, 0x09u, 0x00u}, // 3: Shadow > 0
    {0x7Du, 0x88u, 0x00u}, // 4: Radiance > 0
    {0x5Du, 0x00u, 0x00u}, // 5: Flame + Intel
    {0x60u, 0x00u, 0x00u}, // 6: Frost + Intel
    {0x63u, 0x00u, 0x00u}, // 7: Thunder + Intel
    {0x6Au, 0x00u, 0x00u}, // 8: Shadow + Intel
    {0x4Du, 0x00u, 0x00u}, // 9: Radiance + Intel
    {0x00u, 0x00u, 0x00u}, // 10: unused
    {0x27u, 0x00u, 0x00u}, // 11: Warrior > 0
    {0x1Au, 0x00u, 0x00u}, // 12: Counter > 0
    {0x73u, 0x48u, 0x49u}, // 13: Intel > 0
    {0x37u, 0x00u, 0x00u}, // 14: Flame + Shadow
}};

[[nodiscard]] bool IsModifierGene(GeneId gene) noexcept {
    return gene == GeneId::Thorn || gene == GeneId::Reverse || gene == GeneId::Mutant || gene == GeneId::Trance;
}

void AppendDragonComboAbilities(DragonSpliceResult& out, usize combo_index) noexcept {
    if (combo_index >= kDragonComboCount) return;
    for (const u8 ab : kDragonComboAbilities[combo_index]) {
        if (ab == 0u) break;
        bool exists = false;
        for (usize j = 0u; j < out.ability_count; ++j) {
            if (out.abilities[j] == ab) {
                exists = true;
                break;
            }
        }
        if (exists) continue;
        if (out.ability_count >= kDragonMaxAbilities) return;
        out.abilities[out.ability_count++] = ab;
    }
}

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

DragonCatalog::DragonCatalog() : m_genes(internal::BuildDefaultGenes()), m_splices(internal::BuildDefaultSplices()) {}

DragonCatalog::DragonCatalog(const core::CatalogView& catalog)
    : m_genes(internal::BuildDefaultGenes()), m_splices(internal::BuildDefaultSplices()) {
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

Opt<DragonSpliceId> DragonCatalog::MatchPartyFusion(Span<const GeneId> genes, Span<const u8> living_other_char_ids,
                                                    u8& out_palette) noexcept {
    if (living_other_char_ids.size() < 2u) return {};
    const bool plus = genes.size() >= 2u && !HasGene(genes, GeneId::Failure);
    const bool has_nina =
        HasChar(living_other_char_ids, kCharNinaChild) || HasChar(living_other_char_ids, kCharNinaAdult);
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
        if (genes[i] == GeneId::Empty || IsModifierGene(genes[i])) continue;
        const auto& row = Gene(genes[i]).affinities;
        for (usize col = 0u; col < kDragonAffinityCount; ++col) totals[col] += row[col];
    }
    // Retail Battle_ComputeDragonAffinity order: Reverse negates cols 0..9, Thorn/Trance double cols 0..13,
    // and Mutant applies per-column random jitter.
    if (HasGene(genes, GeneId::Reverse)) {
        for (usize col = 0u; col < kAffinityReverseColLimit; ++col) totals[col] = -totals[col];
    }
    if (HasGene(genes, GeneId::Thorn) || HasGene(genes, GeneId::Trance)) {
        for (usize col = 0u; col < kDragonAffinityCount; ++col) totals[col] *= 2;
    }
    if (HasGene(genes, GeneId::Mutant) && rng != nullptr) {
        for (usize col = 0u; col < kDragonAffinityCount; ++col) {
            if (totals[col] == 0) {
                if (rng->Range(0u, kMutantZeroRollMax) == 0u) {
                    totals[col] = rng->Range(0u, 1u) != 0u ? 1 : -1;
                }
            } else if (rng->Range(0u, 1u) != 0u) {
                totals[col] += rng->Range(0u, 1u) != 0u ? 1 : -1;
            }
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

    // Elemental palette selection across Flame/Frost/Thunder/Shadow/Radiance (cols 0..4).
    u8 positive_elem_count = 0u;
    u8 last_positive_elem = 0u;
    for (usize col = 0u; col < kAffinityElementCount; ++col) {
        if (totals[col] > 0) {
            ++positive_elem_count;
            last_positive_elem = static_cast<u8>(col + 1u);
        }
    }
    out.palette_id = positive_elem_count >= 2u ? kMultiElementPaletteId : last_positive_elem;

    const std::array<usize, kDragonStatCount> cols{
        kAffinityHpCol, kAffinityPowerCol, kAffinityDefenseCol, kAffinitySpeedCol, kAffinityIntelCol,
    };
    for (usize i = 0u; i < kDragonStatCount; ++i) {
        const auto idx =
            static_cast<usize>(std::clamp(totals[cols[i]] + kAffinityBonusBias, 0, kAffinityBonusMaxIndex));
        out.multipliers_tenths[i] = std::max(1, out.multipliers_tenths[i] + kAffinityStatBonuses[idx]);
    }

    // Dynamic elemental resistances from retail s_BattleAffinityLevelBonus.
    const auto resist_for = [&](usize group, usize col) noexcept -> u8 {
        const auto idx = static_cast<usize>(std::clamp(totals[col] + kAffinityBonusBias, 0, kAffinityBonusMaxIndex));
        return kAffinityResistTable[group][idx];
    };
    out.resistances[0] = resist_for(0u, kAffinityFlameCol);    // Fire
    out.resistances[1] = resist_for(0u, kAffinityFrostCol);    // Frost
    out.resistances[2] = resist_for(0u, kAffinityThunderCol);  // Electric
    out.resistances[3] = 2u;                                   // Earth
    out.resistances[4] = 2u;                                   // Wind
    out.resistances[5] = resist_for(2u, kAffinityRadianceCol); // Holy
    out.resistances[6] = 2u;                                   // Psionic
    out.resistances[7] = resist_for(1u, kAffinityShadowCol);   // Status
    out.resistances[8] = resist_for(1u, kAffinityShadowCol);   // Death

    // Gene-derived breath/spell action list (retail Battle_BuildGeneActionList).
    if (totals[kAffinityFlameCol] > 0) {
        AppendDragonComboAbilities(out, 0u);
        if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 5u);
        if (totals[kAffinityShadowCol] > 0) AppendDragonComboAbilities(out, 14u);
    }
    if (totals[kAffinityFrostCol] > 0) {
        AppendDragonComboAbilities(out, 1u);
        if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 6u);
    }
    if (totals[kAffinityThunderCol] > 0) {
        AppendDragonComboAbilities(out, 2u);
        if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 7u);
    }
    if (totals[kAffinityShadowCol] > 0) {
        AppendDragonComboAbilities(out, 3u);
        if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 8u);
    }
    if (totals[kAffinityRadianceCol] > 0) {
        AppendDragonComboAbilities(out, 4u);
        if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 9u);
    }
    if (totals[kAffinityCounterCol] > 0) AppendDragonComboAbilities(out, 12u);
    if (totals[kAffinityWarriorCol] > 0) AppendDragonComboAbilities(out, 11u);
    if (totals[kAffinityIntelCol] > 0) AppendDragonComboAbilities(out, 13u);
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
        constexpr usize kCopy = std::min(ElementalAffinity::kElementCount, kDragonResistCount);
        for (usize i = 0u; i < kCopy; ++i) state.saved_resistances[i] = actor.affinity.resistance[i];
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

    constexpr usize kCopy = std::min(ElementalAffinity::kElementCount, kDragonResistCount);
    for (usize i = 0u; i < kCopy; ++i) actor.affinity.resistance[i] = res.resistances[i];
    state.abilities = res.abilities;
    state.ability_count = res.ability_count;
    state.palette_id = res.palette_id;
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
    constexpr usize kCopy = std::min(ElementalAffinity::kElementCount, kDragonResistCount);
    for (usize i = 0u; i < kCopy; ++i) actor.affinity.resistance[i] = state.saved_resistances[i];
    state.abilities.fill(0u);
    state.ability_count = 0u;
    state.palette_id = 0u;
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
