#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/party/party.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3::party {
namespace {

using ::core::literals::operator""_id;

constexpr u32 kWisdomFruitItemId = 15u;
constexpr u32 kFlowerJewelItemId = 41u;
constexpr u32 kDlonzoMinWeapons = 15u;
constexpr u32 kFahlMinBattles = 30u;
constexpr u32 kGiottoMinFishPoints = 2000u;
constexpr u32 kEmitaiFeeZenny = 10000u;
constexpr u32 kHachioFoodFullMask = 0x0Fu;
constexpr u32 kLadonMinGenes = 18u;
constexpr i32 kMaxElementalResistRank = 7;
constexpr StrID kMasterSecondarySourceId = "master.secondary"_id;
constexpr StrView kMasterModBagNamespace = "bof3";
constexpr StrView kMasterAppliedResistPrefix = "master_res_";
constexpr StrView kMasterSurpriseKey = "master_surprise";
constexpr StrView kMasterReprisalKey = "master_reprisal";

// Milestone ability IDs granted by Masters.
constexpr u32 kAbilitySuperCombo = 3u;
constexpr u32 kAbilityMindSword = 6u;
constexpr u32 kAbilityUnmotivate = 10u;
constexpr u32 kAbilityCharge = 15u;
constexpr u32 kAbilityAura = 19u;
constexpr u32 kAbilityDisembowel = 20u;
constexpr u32 kAbilityCounter = 26u;
constexpr u32 kAbilityRecall = 36u;
constexpr u32 kAbilityWarShout = 38u;
constexpr u32 kAbilityFocus = 39u;
constexpr u32 kAbilityEnlighten = 40u;
constexpr u32 kAbilityBerserk = 41u;
constexpr u32 kAbilityMindsEye = 42u;
constexpr u32 kAbilityWardOfLight = 43u;
constexpr u32 kAbilitySanctuary = 58u;
constexpr u32 kAbilityCelerity = 62u;
constexpr u32 kAbilitySuddenDeath = 63u;
constexpr u32 kAbilityTrump = 140u;
constexpr u32 kAbilityResist = 153u;
constexpr u32 kAbilityMightyChop = 154u;
constexpr u32 kAbilityHolyStrike = 156u;
constexpr u32 kAbilityDemonbane = 157u;
constexpr u32 kAbilityCharm = 158u;
constexpr u32 kAbilityMeditation = 163u;
constexpr u32 kAbilityFeignSwing = 164u;
constexpr u32 kAbilityBackhand = 165u;
constexpr u32 kAbilityMonopolize = 166u;
constexpr u32 kAbilityBenediction = 169u;
constexpr u32 kAbilityRiskyBlow = 170u;
constexpr u32 kAbilityShadowwalk = 171u;
constexpr u32 kAbilityMagicBall = 172u;
constexpr u32 kAbilityIntimidate = 173u;
constexpr u32 kAbilityPurifySkill = 179u;
constexpr u32 kAbilityShieldSkill = 185u;
constexpr u32 kAbilityBarrierSkill = 188u;
constexpr u32 kAbilityInfernoSkill = 195u;
constexpr u32 kAbilityFrostSkill = 196u;
constexpr u32 kAbilityBlizzardSkill = 198u;
constexpr u32 kAbilityMyollnirSkill = 201u;
constexpr u32 kAbilityTyphoonSkill = 203u;
constexpr u32 kAbilitySiroccoSkill = 206u;
constexpr u32 kAbilityKyrieSkill = 207u;
constexpr u32 kAbilitySteal = 216u;

struct MasterSeed {
    MasterId id = MasterId::Bunyan;
    StrView slug{};
    StrView display_name{};
    MasterStatDeltas deltas{};
    std::array<MasterMilestone, kMaxMasterMilestones> milestones{};
    u8 milestone_count = 0u;
    MasterSpecialRewardKind special_reward = MasterSpecialRewardKind::None;
    u32 special_reward_levels = 0u;
    std::array<MasterSecondaryMod, kMaxMasterSecondaryMods> secondary_mods{};
    u8 secondary_mod_count = 0u;
    MasterPrerequisite prerequisite{};
    u16 battle_encounter_id = 0u;
    Opt<battle::FormationId> unlocked_formation{};
};

// Master stat growth deltas, skill milestones, secondary mods (vab_program_offsets.c),
// prerequisites, battle encounters, and 3-level special rewards (sisyou/00/master.c).
// Bais/Lang/Lee/Wynn have 0 skill milestones and grant 3-level special rewards.
constexpr std::array<MasterSeed, kMasterCount> kRetailMasters{{
    {MasterId::Bunyan,
     "bunyan",
     "Bunyan",
     {2, -2, 2, 1, 0, -3},
     {{{2u, kAbilityRiskyBlow}, {5u, kAbilityFocus}, {8u, kAbilitySuperCombo}, {10u, kAbilityDisembowel}}},
     4u,
     MasterSpecialRewardKind::None,
     0u,
     {},
     0u,
     {MasterPrereqKind::None, 0u, 0u, "Visit Bunyan in Cedar Woods."},
     0u,
     {}},
    {MasterId::Mygas,
     "mygas",
     "Mygas",
     {0, 1, -1, -1, 0, 2},
     {{{1u, kAbilityFrostSkill}, {4u, kAbilityMeditation}, {6u, kAbilityMagicBall}, {8u, kAbilityTyphoonSkill}}},
     4u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::SurpriseChance, 5}, {MasterModKind::Evasion, -2}}},
     2u,
     {MasterPrereqKind::DonateAllZenny, 0u, 0u, "Donate all current Zenny to Mygas."},
     0u,
     {}},
    {MasterId::Yggdrasil,
     "yggdrasil",
     "Yggdrasil",
     {-1, 1, -2, 1, 0, 2},
     {{{2u, kAbilitySanctuary}, {5u, kAbilityRecall}, {8u, kAbilityShieldSkill}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::FireResist, -1}}},
     1u,
     {MasterPrereqKind::GiveWisdomFruit, 1u, kWisdomFruitItemId, "Offer a Wisdom Fruit."},
     0u,
     {}},
    {MasterId::Dlonzo,
     "dlonzo",
     "D'lonzo",
     {-1, -2, 1, 0, 1, 0},
     {{{2u, kAbilityMonopolize}, {3u, kAbilityIntimidate}, {4u, kAbilitySteal}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::SurpriseChance, 10}, {MasterModKind::Evasion, 5}, {MasterModKind::Accuracy, 5}}},
     3u,
     {MasterPrereqKind::DistinctWeaponsCount, kDlonzoMinWeapons, 0u, "Carry at least 15 different weapons."},
     0u,
     {}},
    {MasterId::Fahl,
     "fahl",
     "Fahl",
     {4, 0, 1, 3, -3, -3},
     {{{2u, kAbilityCharge}, {4u, kAbilityCounter}, {6u, kAbilityResist}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::Evasion, -5}}},
     1u,
     {MasterPrereqKind::BattlesWithoutRest, kFahlMinBattles, 0u, "Fight 30 battles without resting."},
     0u,
     {}},
    {MasterId::Durandal,
     "durandal",
     "Durandal",
     {0, 0, 0, 0, 0, 0},
     {{{1u, kAbilityUnmotivate}, {2u, kAbilityFeignSwing}, {3u, kAbilityBackhand}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {},
     0u,
     {MasterPrereqKind::None, 0u, 0u, "Speak to Durandal at the Arena."},
     0u,
     {}},
    {MasterId::Giotto,
     "giotto",
     "Giotto",
     {4, 3, -1, -1, -1, -1},
     {{{2u, kAbilityTrump}, {5u, kAbilityBerserk}, {8u, kAbilitySuddenDeath}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {},
     0u,
     {MasterPrereqKind::FishingPoints, kGiottoMinFishPoints, 0u, "Earn at least 2,000 fishing points."},
     0u,
     {}},
    {MasterId::Hondara,
     "hondara",
     "Hondara",
     {0, 1, -2, 0, 0, 1},
     {{{2u, kAbilityPurifySkill}, {5u, kAbilityKyrieSkill}, {8u, kAbilityBenediction}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::HolyResist, 1}, {MasterModKind::DeathResist, 2}}},
     2u,
     {MasterPrereqKind::None, 0u, 0u, "Speak to Hondara in Urkan Tapa."},
     0u,
     {}},
    {MasterId::Emitai,
     "emitai",
     "Emitai",
     {0, 4, -2, -2, 0, 4},
     {{{2u, kAbilityBarrierSkill}, {4u, kAbilityMindSword}, {6u, kAbilityEnlighten}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {},
     0u,
     {MasterPrereqKind::PayZenny, kEmitaiFeeZenny, 0u, "Pay Emitai 10,000 Zenny."},
     kMasterEmitaiEncounterId,
     {}},
    {MasterId::Deis,
     "deis",
     "Deis",
     {-3, 3, 1, -3, 1, 3},
     {{{2u, kAbilityInfernoSkill},
       {5u, kAbilityBlizzardSkill},
       {8u, kAbilityMyollnirSkill},
       {11u, kAbilitySiroccoSkill},
       {15u, kAbilityCelerity}}},
     5u,
     MasterSpecialRewardKind::None,
     0u,
     {},
     0u,
     {MasterPrereqKind::AwakenDeis, 1u, 0u, "Awaken Deis in Angel Tower."},
     0u,
     {}},
    {MasterId::Hachio,
     "hachio",
     "Hachio",
     {2, -2, 2, 1, -1, -1},
     {{{2u, kAbilityMightyChop}, {4u, kAbilityDemonbane}}},
     2u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::CriticalChance, 3}}},
     1u,
     {MasterPrereqKind::DeliverFourFoods, kHachioFoodFullMask, 0u,
      "Bring Beef Jerky, Martian Squid, Swallow Eye, and Angler."},
     0u,
     {}},
    // Bais, Lang, Lee, Wynn: 0 skill milestones; each grants a 3-level special reward.
    {MasterId::Bais,
     "bais",
     "Bais",
     {0, 0, 1, 0, 0, 0},
     {},
     0u,
     MasterSpecialRewardKind::UnlockAttackFormation,
     kSpecialMasterRewardLevels,
     {},
     0u,
     {MasterPrereqKind::WinHideAndSeek, 1u, 0u, "Win Hide-and-Seek in Wyndia."},
     0u,
     battle::FormationId::Attack},
    {MasterId::Lang,
     "lang",
     "Lang",
     {0, 0, 0, 1, 0, 0},
     {},
     0u,
     MasterSpecialRewardKind::GrantCupidsLyre,
     kSpecialMasterRewardLevels,
     {},
     0u,
     {MasterPrereqKind::WinHideAndSeek, 1u, 0u, "Win Hide-and-Seek in Wyndia."},
     0u,
     {}},
    {MasterId::Lee,
     "lee",
     "Lee",
     {0, 0, 0, 0, 0, 1},
     {},
     0u,
     MasterSpecialRewardKind::UnlockChainFormation,
     kSpecialMasterRewardLevels,
     {},
     0u,
     {MasterPrereqKind::WinHideAndSeek, 1u, 0u, "Win Hide-and-Seek in Wyndia."},
     0u,
     battle::FormationId::Chain},
    {MasterId::Wynn,
     "wynn",
     "Wynn",
     {1, 0, 0, 0, 0, 0},
     {},
     0u,
     MasterSpecialRewardKind::UnlockRefugeFormation,
     kSpecialMasterRewardLevels,
     {},
     0u,
     {MasterPrereqKind::WinHideAndSeek, 1u, 0u, "Win Hide-and-Seek in Wyndia."},
     0u,
     battle::FormationId::Refuge},
    {MasterId::Ladon,
     "ladon",
     "Ladon",
     {-6, -6, 2, 2, 1, 2},
     {{{3u, kAbilityMindsEye}, {5u, kAbilityHolyStrike}, {7u, kAbilityWardOfLight}, {9u, kAbilityAura}}},
     4u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::FireResist, 3}, {MasterModKind::StatusResist, 1}, {MasterModKind::DeathResist, 1}}},
     3u,
     {MasterPrereqKind::CollectAllDragonGenes, kLadonMinGenes, 0u, "Collect all 18 Dragon Genes."},
     0u,
     {}},
    {MasterId::Meryleep,
     "meryleep",
     "Meryleep",
     {-1, 0, -1, -1, 2, 0},
     {{{2u, kAbilityCharm}, {5u, kAbilityShadowwalk}, {8u, kAbilityWarShout}}},
     3u,
     MasterSpecialRewardKind::None,
     0u,
     {{{MasterModKind::Evasion, 10}}},
     1u,
     {MasterPrereqKind::GiveFlowerJewel, 1u, kFlowerJewelItemId, "Offer a Flower Jewel."},
     0u,
     {}},
}};

std::array<MasterRecord, kMasterCount> BuildDefaultMasters() {
    std::array<MasterRecord, kMasterCount> out{};
    for (usize i = 0u; i < kMasterCount; ++i) {
        const MasterSeed& s = kRetailMasters[i];
        out[i].id = s.id;
        out[i].slug = s.slug;
        out[i].name = Str{s.display_name};
        out[i].deltas = s.deltas;
        out[i].milestones = s.milestones;
        out[i].milestone_count = s.milestone_count;
        out[i].special_reward = s.special_reward;
        out[i].special_reward_levels = s.special_reward_levels;
        out[i].secondary_mods = s.secondary_mods;
        out[i].secondary_mod_count = s.secondary_mod_count;
        out[i].prerequisite = s.prerequisite;
        out[i].battle_encounter_id = s.battle_encounter_id;
        out[i].unlocked_formation = s.unlocked_formation;
    }
    return out;
}

[[nodiscard]] i32 ResistIndexForMod(MasterModKind kind) noexcept {
    switch (kind) {
    case MasterModKind::FireResist:
        return 0;
    case MasterModKind::FrostResist:
        return 1;
    case MasterModKind::ElectricResist:
        return 2;
    case MasterModKind::EarthResist:
        return 3;
    case MasterModKind::WindResist:
        return 4;
    case MasterModKind::HolyResist:
        return 5;
    case MasterModKind::PsionicResist:
        return 6;
    case MasterModKind::StatusResist:
        return 7;
    case MasterModKind::DeathResist:
        return 8;
    default:
        return -1;
    }
}

void HydrateMilestones(MasterRecord& master, const sim::PrototypeRecord& rec) {
    // Do not overwrite special-reward masters (Bais/Lang/Lee/Wynn) with placeholder skills.
    if (master.special_reward != MasterSpecialRewardKind::None) return;
    u8 count = 0u;
    for (usize i = 0u; i < kMaxMasterMilestones; ++i) {
        const Str lvl_key = i == 0u ? Str{"milestone_level"} : "milestone_level_" + std::to_string(i);
        const Str skill_key = i == 0u ? Str{"milestone_skill"} : "milestone_skill_" + std::to_string(i);
        if (!rec.numbers.contains(lvl_key) || !rec.numbers.contains(skill_key)) break;
        master.milestones[count++] = {
            .levels_required = core::CatalogView::ReadU32(rec, lvl_key),
            .skill_id = core::CatalogView::ReadU32(rec, skill_key),
        };
    }
    if (count > 0u) master.milestone_count = count;
}

[[nodiscard]] u32 EvalLevelThreshold(sim::RulePipelineRegistry* rules, ::core::FrameArena* arena, u32 base_threshold,
                                     MasterId master_id, CharacterId member) {
    if (rules == nullptr || arena == nullptr) return base_threshold;
    const std::array<core::ArenaRuleParam, 1u> params{{
        {"master_id"_id, static_cast<::core::f64>(master_id)},
    }};
    const auto res = core::EvaluateArenaRule(*rules, *arena, "master.level_threshold"_id,
                                             static_cast<::core::f64>(base_threshold), {}, params, member.Raw());
    return res.value <= 0.0 ? 0u : static_cast<u32>(std::llround(res.value));
}

[[nodiscard]] i32 EvalStatDelta(sim::RulePipelineRegistry* rules, ::core::FrameArena* arena, i32 base_delta,
                                StrID stat_tag, MasterId master_id, CharacterId member) {
    if (rules == nullptr || arena == nullptr) return base_delta;
    const std::array<core::ArenaRuleParam, 1u> params{{
        {"master_id"_id, static_cast<::core::f64>(master_id)},
    }};
    const auto res = core::EvaluateArenaRule(*rules, *arena, "master.stat_delta"_id,
                                             static_cast<::core::f64>(base_delta), stat_tag, params, member.Raw());
    return static_cast<i32>(std::llround(res.value));
}

} // namespace

MasterRoster::MasterRoster() : m_records(BuildDefaultMasters()) {}

MasterRoster::MasterRoster(const core::CatalogView& catalog) : m_records(BuildDefaultMasters()) {
    HydrateFromCatalog(catalog);
}

void MasterRoster::HydrateFromCatalog(const core::CatalogView& catalog) {
    for (MasterRecord& master : m_records) {
        const auto* rec = catalog.FindMaster(master.slug);
        if (rec == nullptr) continue;
        const StrView name = core::CatalogView::ReadStr(*rec, "name");
        if (!name.empty()) master.name = Str{name};
        master.deltas.hp = core::CatalogView::ReadI32(*rec, "hp_mod", master.deltas.hp);
        master.deltas.ap = core::CatalogView::ReadI32(*rec, "ap_mod", master.deltas.ap);
        master.deltas.power = core::CatalogView::ReadI32(*rec, "pwr_mod", master.deltas.power);
        master.deltas.defense = core::CatalogView::ReadI32(*rec, "def_mod", master.deltas.defense);
        master.deltas.agility = core::CatalogView::ReadI32(*rec, "agl_mod", master.deltas.agility);
        master.deltas.intelligence = core::CatalogView::ReadI32(*rec, "intel_mod", master.deltas.intelligence);
        HydrateMilestones(master, *rec);
    }
}

const MasterRecord& MasterRoster::Get(MasterId id) const noexcept {
    const auto idx = static_cast<usize>(id);
    return m_records[idx < kMasterCount ? idx : 0u];
}

const MasterRecord* MasterRoster::FindBySlug(StrView slug) const noexcept {
    const auto* const it = std::ranges::find_if(m_records, [slug](const MasterRecord& m) { return m.slug == slug; });
    return it != m_records.end() ? it : nullptr;
}

MasterPrereqResult MasterRoster::CheckPrerequisite(MasterId id, const MasterEnrollContext& ctx) const noexcept {
    const MasterPrerequisite& req = Get(id).prerequisite;
    const auto has_item = [&](u32 item_id) noexcept {
        return ctx.inventory != nullptr &&
               StackCount(*ctx.inventory, MakeItemStackId(kCategoryConsumable, item_id)) > 0;
    };
    const i64 wallet = ctx.inventory != nullptr ? ctx.inventory->currency : ctx.zenny;
    switch (req.kind) {
    case MasterPrereqKind::None:
        return {.satisfied = true, .reason = req.description};
    case MasterPrereqKind::DonateAllZenny:
        return {.satisfied = wallet >= 0, .reason = req.description};
    case MasterPrereqKind::GiveWisdomFruit:
        return {.satisfied = ctx.has_wisdom_fruit || has_item(req.item_id), .reason = req.description};
    case MasterPrereqKind::DistinctWeaponsCount:
        return {.satisfied = ctx.distinct_weapons >= req.threshold, .reason = req.description};
    case MasterPrereqKind::BattlesWithoutRest:
        return {.satisfied = ctx.battles_without_rest >= req.threshold, .reason = req.description};
    case MasterPrereqKind::FishingPoints:
        return {.satisfied = ctx.fishing_points >= req.threshold, .reason = req.description};
    case MasterPrereqKind::PayZenny:
        return {.satisfied = wallet >= static_cast<i64>(req.threshold), .reason = req.description};
    case MasterPrereqKind::AwakenDeis:
        return {.satisfied = ctx.deis_awakened, .reason = req.description};
    case MasterPrereqKind::DeliverFourFoods:
        return {.satisfied = (ctx.hachio_food_mask & req.threshold) == req.threshold, .reason = req.description};
    case MasterPrereqKind::WinHideAndSeek:
        return {.satisfied = ctx.hide_and_seek_won, .reason = req.description};
    case MasterPrereqKind::CollectAllDragonGenes:
        return {.satisfied = ctx.unlocked_genes >= req.threshold, .reason = req.description};
    case MasterPrereqKind::GiveFlowerJewel:
        return {.satisfied = ctx.has_flower_jewel || has_item(req.item_id), .reason = req.description};
    }
    return {.satisfied = false, .reason = req.description};
}

MasterPrereqResult MasterRoster::TryEnrollWithPrerequisite(PartyRoster& roster, CharacterId member, MasterId id,
                                                           MasterEnrollContext& ctx) const {
    const MasterPrereqResult check = CheckPrerequisite(id, ctx);
    if (!check.satisfied) return check;
    auto* ch = roster.Find(member);
    if (ch == nullptr) return {.satisfied = false, .reason = "Invalid party member."};

    const MasterPrerequisite& req = Get(id).prerequisite;
    if (req.kind == MasterPrereqKind::DonateAllZenny) {
        if (ctx.inventory != nullptr) ctx.inventory->currency = 0;
        ctx.zenny = 0;
    } else if (req.kind == MasterPrereqKind::PayZenny) {
        const i64 fee = static_cast<i64>(req.threshold);
        if (ctx.inventory != nullptr) ctx.inventory->currency -= fee;
        ctx.zenny = std::max<i64>(0, ctx.zenny - fee);
    } else if (req.kind == MasterPrereqKind::GiveWisdomFruit || req.kind == MasterPrereqKind::GiveFlowerJewel) {
        if (ctx.inventory != nullptr) {
            (void)RemoveStack(*ctx.inventory, MakeItemStackId(kCategoryConsumable, req.item_id), 1);
        }
        if (req.kind == MasterPrereqKind::GiveWisdomFruit) ctx.has_wisdom_fruit = false;
        if (req.kind == MasterPrereqKind::GiveFlowerJewel) ctx.has_flower_jewel = false;
    }

    RemoveSecondaryMods(*ch);
    Enroll(*ch, id);
    ApplySecondaryMods(*ch);
    return {.satisfied = true, .reason = "Apprenticeship accepted."};
}

MasterSecondarySummary MasterRoster::ComputeSecondaryModifiers(MasterId id) const noexcept {
    MasterSecondarySummary out{};
    const MasterRecord& rec = Get(id);
    for (u8 i = 0u; i < rec.secondary_mod_count; ++i) {
        const auto& mod = rec.secondary_mods[i];
        const i32 res_idx = ResistIndexForMod(mod.kind);
        if (res_idx >= 0 && static_cast<usize>(res_idx) < ElementalAffinity::kElementCount) {
            out.resist_deltas[static_cast<usize>(res_idx)] += mod.delta;
            continue;
        }
        switch (mod.kind) {
        case MasterModKind::SurpriseChance:
            out.surprise_chance += mod.delta;
            break;
        case MasterModKind::ReprisalChance:
            out.reprisal_chance += mod.delta;
            break;
        case MasterModKind::CriticalChance:
            out.critical_chance += mod.delta;
            break;
        case MasterModKind::Evasion:
            out.evasion += mod.delta;
            break;
        case MasterModKind::Accuracy:
            out.accuracy += mod.delta;
            break;
        default:
            break;
        }
    }
    return out;
}

MasterSecondarySummary MasterRoster::ComputeSecondaryModifiers(const Character& member) const noexcept {
    if (!member.apprenticeship.current_master.has_value()) return {};
    return ComputeSecondaryModifiers(*member.apprenticeship.current_master);
}

void MasterRoster::RemoveSecondaryMods(Character& member) noexcept {
    (void)DetachModifiersBySource(member, kMasterSecondarySourceId);
    for (usize idx = 0u; idx < ElementalAffinity::kElementCount; ++idx) {
        const Str key = Str{kMasterAppliedResistPrefix} + std::to_string(idx);
        if (const auto* val = member.mod_data.Find(kMasterModBagNamespace, key)) {
            if (const auto* prev = std::get_if<i64>(val)) {
                const i32 restored =
                    std::clamp(static_cast<i32>(member.affinity.resistance[idx]) - static_cast<i32>(*prev), 0,
                               kMaxElementalResistRank);
                member.affinity.resistance[idx] = static_cast<u8>(restored);
            }
            (void)member.mod_data.Erase(kMasterModBagNamespace, key);
        }
    }
    (void)member.mod_data.Erase(kMasterModBagNamespace, kMasterSurpriseKey);
    (void)member.mod_data.Erase(kMasterModBagNamespace, kMasterReprisalKey);
}

void MasterRoster::ApplySecondaryMods(Character& member) const {
    RemoveSecondaryMods(member);
    if (!member.apprenticeship.current_master.has_value()) return;
    const MasterSecondarySummary sum = ComputeSecondaryModifiers(*member.apprenticeship.current_master);
    const auto add_stat = [&](StatKind stat, i32 delta) {
        if (delta == 0) return;
        AttachModifier(member, StatModifier{
                                   .source_id = kMasterSecondarySourceId,
                                   .stat = stat,
                                   .op = ModifierOp::Flat,
                                   .value = static_cast<f64>(delta),
                               });
    };
    add_stat(StatKind::CritRate, sum.critical_chance);
    add_stat(StatKind::Evasion, sum.evasion);
    add_stat(StatKind::Accuracy, sum.accuracy);
    if (sum.surprise_chance != 0)
        member.mod_data.SetInt(kMasterModBagNamespace, kMasterSurpriseKey, sum.surprise_chance);
    if (sum.reprisal_chance != 0)
        member.mod_data.SetInt(kMasterModBagNamespace, kMasterReprisalKey, sum.reprisal_chance);

    for (usize idx = 0u; idx < ElementalAffinity::kElementCount; ++idx) {
        if (sum.resist_deltas[idx] == 0) continue;
        const i32 before = static_cast<i32>(member.affinity.resistance[idx]);
        const i32 after = std::clamp(before + sum.resist_deltas[idx], 0, kMaxElementalResistRank);
        const i32 applied = after - before;
        member.affinity.resistance[idx] = static_cast<u8>(after);
        if (applied != 0) {
            const Str key = Str{kMasterAppliedResistPrefix} + std::to_string(idx);
            member.mod_data.SetInt(kMasterModBagNamespace, key, applied);
        }
    }
}

bool MasterRoster::ClaimSpecialReward(MasterSpecialRewardKind reward, Inventory* inventory,
                                      u8* unlocked_formations_mask) {
    switch (reward) {
    case MasterSpecialRewardKind::UnlockAttackFormation:
        if (unlocked_formations_mask != nullptr) {
            *unlocked_formations_mask |= static_cast<u8>(1u << static_cast<u8>(battle::FormationId::Attack));
            return true;
        }
        return false;
    case MasterSpecialRewardKind::GrantCupidsLyre:
        if (inventory != nullptr) {
            return AddStack(*inventory, MakeItemStackId(kCategoryAccessory, kCupidsLyreAccessoryId), 1) > 0;
        }
        return false;
    case MasterSpecialRewardKind::UnlockChainFormation:
        if (unlocked_formations_mask != nullptr) {
            *unlocked_formations_mask |= static_cast<u8>(1u << static_cast<u8>(battle::FormationId::Chain));
            return true;
        }
        return false;
    case MasterSpecialRewardKind::UnlockRefugeFormation:
        if (unlocked_formations_mask != nullptr) {
            *unlocked_formations_mask |= static_cast<u8>(1u << static_cast<u8>(battle::FormationId::Refuge));
            return true;
        }
        return false;
    case MasterSpecialRewardKind::None:
        break;
    }
    return false;
}

void MasterRoster::Enroll(MasterApprenticeship& app, MasterId id) noexcept {
    app.current_master = id;
    app.levels_under_master = 0u;
    app.special_reward_claimed = false;
}

void MasterRoster::Enroll(Character& member, MasterId id) noexcept {
    Enroll(member.apprenticeship, id);
}

void MasterRoster::Enroll(PartyRoster& roster, CharacterId member, MasterId id) noexcept {
    if (auto* c = roster.Find(member)) {
        Enroll(*c, id);
    }
}

void MasterRoster::Quit(MasterApprenticeship& app) noexcept {
    app.current_master.reset();
    app.levels_under_master = 0u;
    app.special_reward_claimed = false;
}

void MasterRoster::Quit(Character& member) noexcept {
    RemoveSecondaryMods(member);
    Quit(member.apprenticeship);
}

void MasterRoster::Quit(PartyRoster& roster, CharacterId member) noexcept {
    if (auto* c = roster.Find(member)) {
        Quit(*c);
    }
}

Opt<MasterId> MasterRoster::CurrentMaster(const MasterApprenticeship& app) noexcept {
    return app.current_master;
}

Opt<MasterId> MasterRoster::CurrentMaster(const Character& member) noexcept {
    return member.apprenticeship.current_master;
}

Opt<MasterId> MasterRoster::CurrentMaster(const PartyRoster& roster, CharacterId member) noexcept {
    const auto* c = roster.Find(member);
    return c != nullptr ? c->apprenticeship.current_master : Opt<MasterId>{};
}

MasterLevelUpOutcome MasterRoster::ApplyLevelUp(MasterApprenticeship& app, CharacterProgression& prog,
                                                CharacterId member_id, sim::RulePipelineRegistry* rules,
                                                ::core::FrameArena* arena) const {
    MasterLevelUpOutcome out{};
    if (!app.current_master.has_value()) return out;

    const MasterId master_id = *app.current_master;
    const MasterRecord& rec = Get(master_id);
    ++app.levels_under_master;

    out.applied_deltas = MasterStatDeltas{
        .hp = EvalStatDelta(rules, arena, rec.deltas.hp, "hp"_id, master_id, member_id),
        .ap = EvalStatDelta(rules, arena, rec.deltas.ap, "ap"_id, master_id, member_id),
        .power = EvalStatDelta(rules, arena, rec.deltas.power, "power"_id, master_id, member_id),
        .defense = EvalStatDelta(rules, arena, rec.deltas.defense, "defense"_id, master_id, member_id),
        .agility = EvalStatDelta(rules, arena, rec.deltas.agility, "agility"_id, master_id, member_id),
        .intelligence = EvalStatDelta(rules, arena, rec.deltas.intelligence, "intelligence"_id, master_id, member_id),
    };

    struct LessonGrantCtx {
        const MasterRecord* rec = nullptr;
        MasterApprenticeship* app = nullptr;
        CharacterProgression* prog = nullptr;
        MasterLevelUpOutcome* out = nullptr;
        CharacterId member_id = kInvalidCharacterId;
        sim::RulePipelineRegistry* rules = nullptr;
        ::core::FrameArena* arena = nullptr;
    };
    using LessonGrantFn = void (*)(LessonGrantCtx&);
    constexpr usize kLessonPathCount = 2u;
    constexpr std::array<LessonGrantFn, kLessonPathCount> kLessonHandlers{{
        [](LessonGrantCtx& c) {
            for (u8 i = 0u; i < c.rec->milestone_count; ++i) {
                const auto& m = c.rec->milestones[i];
                const u32 req = EvalLevelThreshold(c.rules, c.arena, m.levels_required, c.rec->id, c.member_id);
                if (c.app->levels_under_master < req) continue;
                if (c.prog->AddAbility(m.skill_id)) {
                    c.out->unlocked_skills.push_back(m.skill_id);
                }
            }
        },
        [](LessonGrantCtx& c) {
            const u32 req = EvalLevelThreshold(c.rules, c.arena, c.rec->special_reward_levels, c.rec->id, c.member_id);
            if (!c.app->special_reward_claimed && c.app->levels_under_master >= req) {
                c.app->special_reward_claimed = true;
                c.out->unlocked_special_reward = c.rec->special_reward;
            }
        },
    }};
    LessonGrantCtx ctx{
        .rec = &rec,
        .app = &app,
        .prog = &prog,
        .out = &out,
        .member_id = member_id,
        .rules = rules,
        .arena = arena,
    };
    const usize path_idx = rec.special_reward != MasterSpecialRewardKind::None ? 1u : 0u;
    (void)DispatchByteFrom(kLessonHandlers, 0u, path_idx, ctx);
    return out;
}

MasterLevelUpOutcome MasterRoster::ApplyLevelUp(Character& member, CharacterId member_id,
                                                sim::RulePipelineRegistry* rules, ::core::FrameArena* arena) const {
    return ApplyLevelUp(member.apprenticeship, member.progression, member_id, rules, arena);
}

MasterLevelUpOutcome MasterRoster::ApplyLevelUp(PartyRoster& roster, CharacterId member,
                                                sim::RulePipelineRegistry* rules, ::core::FrameArena* arena) const {
    auto* c = roster.Find(member);
    if (c == nullptr) return {};
    return ApplyLevelUp(*c, member, rules, arena);
}

} // namespace bof3::party
