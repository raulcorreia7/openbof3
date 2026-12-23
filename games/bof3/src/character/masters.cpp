#include "masters.hpp"

#include <bof3/systems/enemy_scaling.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace bof3 {
namespace {

constexpr i64 kDefaultVanillaStatCap = systems::kDefaultPoolRefMax;

// Exact retail milestone ability IDs verified from bof3-decomp origin/enhanced:include/game/ability.h.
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
    MasterStatDeltas deltas{};
    std::array<MasterMilestone, kMaxMasterMilestones> milestones{};
    u8 milestone_count = 0u;
    std::array<MasterStatMod, kMaxMasterMods> secondary_mods{};
    u8 secondary_mod_count = 0u;
};

// Verified byte-for-byte against bof3-decomp origin/enhanced:
//   src/overlays/menu/sisyou/00/master.c (s_MenuMasterStats, s_MenuMasterSkills)
//   src/engine/slus/vab_program_offsets.c (s_CharMasterModScripts, g_CharMasterModifiers)
// Display names are hydrated from GameContent::catalog ("master" records).
constexpr std::array<MasterSeed, kMasterCount> kRetailMasters{{
    {MasterId::Bunyan,
     "bunyan",
     {2, -2, 2, 1, 0, -3},
     {{{2u, kAbilityRiskyBlow}, {5u, kAbilityFocus}, {8u, kAbilitySuperCombo}, {10u, kAbilityDisembowel}}},
     4u,
     {},
     0u},
    {MasterId::Mygas,
     "mygas",
     {0, 1, -1, -1, 0, 2},
     {{{1u, kAbilityFrostSkill}, {4u, kAbilityMeditation}, {6u, kAbilityMagicBall}, {8u, kAbilityTyphoonSkill}}},
     4u,
     {{{MasterModKind::SurpriseChance, 5}, {MasterModKind::Evasion, -2}}},
     2u},
    {MasterId::Yggdrasil,
     "yggdrasil",
     {-1, 1, -2, 1, 0, 2},
     {{{2u, kAbilitySanctuary}, {5u, kAbilityRecall}, {8u, kAbilityShieldSkill}}},
     3u,
     {{{MasterModKind::FireResist, -1}}},
     1u},
    {MasterId::Dlonzo,
     "dlonzo",
     {-1, -2, 1, 0, 1, 0},
     {{{2u, kAbilityMonopolize}, {3u, kAbilityIntimidate}, {4u, kAbilitySteal}}},
     3u,
     {{{MasterModKind::SurpriseChance, 10}, {MasterModKind::Evasion, 5}, {MasterModKind::Accuracy, 5}}},
     3u},
    {MasterId::Fahl,
     "fahl",
     {4, 0, 1, 3, -3, -3},
     {{{2u, kAbilityCharge}, {4u, kAbilityCounter}, {6u, kAbilityResist}}},
     3u,
     {{{MasterModKind::Evasion, -5}}},
     1u},
    {MasterId::Durandal,
     "durandal",
     {0, 0, 0, 0, 0, 0},
     {{{1u, kAbilityUnmotivate}, {2u, kAbilityFeignSwing}, {3u, kAbilityBackhand}}},
     3u,
     {},
     0u},
    {MasterId::Giotto,
     "giotto",
     {4, 3, -1, -1, -1, -1},
     {{{2u, kAbilityTrump}, {5u, kAbilityBerserk}, {8u, kAbilitySuddenDeath}}},
     3u,
     {},
     0u},
    {MasterId::Hondara,
     "hondara",
     {0, 1, -2, 0, 0, 1},
     {{{2u, kAbilityPurifySkill}, {5u, kAbilityKyrieSkill}, {8u, kAbilityBenediction}}},
     3u,
     {{{MasterModKind::HolyResist, 1}, {MasterModKind::DeathResist, 2}}},
     2u},
    {MasterId::Emitai,
     "emitai",
     {0, 4, -2, -2, 0, 4},
     {{{2u, kAbilityBarrierSkill}, {4u, kAbilityMindSword}, {6u, kAbilityEnlighten}}},
     3u,
     {},
     0u},
    {MasterId::Deis,
     "deis",
     {-3, 3, 1, -3, 1, 3},
     {{{2u, kAbilityInfernoSkill},
       {5u, kAbilityBlizzardSkill},
       {8u, kAbilityMyollnirSkill},
       {11u, kAbilitySiroccoSkill},
       {15u, kAbilityCelerity}}},
     5u,
     {},
     0u},
    {MasterId::Hachio,
     "hachio",
     {2, -2, 2, 1, -1, -1},
     {{{2u, kAbilityMightyChop}, {4u, kAbilityDemonbane}}},
     2u,
     {{{MasterModKind::CriticalChance, 3}}},
     1u},
    {MasterId::Bais,
     "bais",
     {0, 0, 1, 0, 0, 0},
     {{{5u, kAbilityRiskyBlow}, {8u, kAbilityFocus}, {12u, kAbilitySuperCombo}}},
     3u,
     {},
     0u},
    {MasterId::Lang,
     "lang",
     {0, 0, 0, 1, 0, 0},
     {{{5u, kAbilityRiskyBlow}, {8u, kAbilityFocus}, {12u, kAbilitySuperCombo}}},
     3u,
     {},
     0u},
    {MasterId::Lee,
     "lee",
     {0, 0, 0, 0, 0, 1},
     {{{5u, kAbilityRiskyBlow}, {8u, kAbilityFocus}, {12u, kAbilitySuperCombo}}},
     3u,
     {},
     0u},
    {MasterId::Wynn,
     "wynn",
     {1, 0, 0, 0, 0, 0},
     {{{5u, kAbilityRiskyBlow}, {8u, kAbilityFocus}, {12u, kAbilitySuperCombo}}},
     3u,
     {},
     0u},
    {MasterId::Ladon,
     "ladon",
     {-6, -6, 2, 2, 1, 2},
     {{{3u, kAbilityMindsEye}, {5u, kAbilityHolyStrike}, {7u, kAbilityWardOfLight}, {9u, kAbilityAura}}},
     4u,
     {{{MasterModKind::FireResist, 3}, {MasterModKind::StatusResist, 1}, {MasterModKind::DeathResist, 1}}},
     3u},
    {MasterId::Meryleep,
     "meryleep",
     {-1, 0, -1, -1, 2, 0},
     {{{2u, kAbilityCharm}, {5u, kAbilityShadowwalk}, {8u, kAbilityWarShout}}},
     3u,
     {{{MasterModKind::Evasion, 10}}},
     1u},
}};

std::array<MasterRecord, kMasterCount> BuildRetailMasters() {
    std::array<MasterRecord, kMasterCount> records{};
    for (usize i = 0u; i < kMasterCount; ++i) {
        const MasterSeed& seed = kRetailMasters[i];
        records[i].id = seed.id;
        records[i].slug = seed.slug;
        records[i].deltas = seed.deltas;
        records[i].milestones = seed.milestones;
        records[i].milestone_count = seed.milestone_count;
        records[i].secondary_mods = seed.secondary_mods;
        records[i].secondary_mod_count = seed.secondary_mod_count;
    }
    return records;
}

[[nodiscard]] i32 ReadNumberOr(const sim::PrototypeRecord& rec, StrView key, i32 fallback) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end()) return fallback;
    return static_cast<i32>(it->second);
}

[[nodiscard]] i64 ApplyDelta(i64 value, i32 delta, i64 floor_val, bool vanilla_caps) noexcept {
    const i64 next = std::max(floor_val, value + static_cast<i64>(delta));
    return vanilla_caps ? std::min(next, kDefaultVanillaStatCap) : next;
}

void HydrateMilestones(MasterRecord& master, const sim::PrototypeRecord& rec) {
    u8 count = 0u;
    for (usize i = 0u; i < kMaxMasterMilestones; ++i) {
        const Str lvl_key = i == 0u ? Str{"milestone_level"} : "milestone_level_" + std::to_string(i);
        const Str skill_key = i == 0u ? Str{"milestone_skill"} : "milestone_skill_" + std::to_string(i);
        const auto lvl_it = rec.numbers.find(lvl_key);
        const auto skill_it = rec.numbers.find(skill_key);
        if (lvl_it == rec.numbers.end() || skill_it == rec.numbers.end()) break;
        master.milestones[count++] = {
            .levels_required = static_cast<u32>(std::max(0.0, lvl_it->second)),
            .skill_id = static_cast<u32>(std::max(0.0, skill_it->second)),
        };
    }
    if (count > 0u) master.milestone_count = count;
}

} // namespace

bool SkillBook::HasSkill(u32 skill_id) const noexcept {
    return std::ranges::find(learned_skills, skill_id) != learned_skills.end();
}

bool SkillBook::AddSkill(u32 skill_id) {
    if (skill_id == 0u || HasSkill(skill_id)) return false;
    learned_skills.push_back(skill_id);
    return true;
}

bool SkillBook::RemoveSkill(u32 skill_id) noexcept {
    const auto it = std::ranges::find(learned_skills, skill_id);
    if (it == learned_skills.end()) return false;
    learned_skills.erase(it);
    return true;
}

MasterRoster::MasterRoster() : m_records(BuildRetailMasters()) {}

void MasterRoster::HydrateFromCatalog(const sim::PrototypeDb& catalog) {
    for (MasterRecord& master : m_records) {
        const auto* rec = catalog.find("master", master.slug);
        if (rec == nullptr) continue;
        if (const auto name_it = rec->strings.find("name"); name_it != rec->strings.end()) {
            master.name = name_it->second;
        }
        master.deltas.hp = ReadNumberOr(*rec, "hp_mod", master.deltas.hp);
        master.deltas.ap = ReadNumberOr(*rec, "ap_mod", master.deltas.ap);
        master.deltas.power = ReadNumberOr(*rec, "pwr_mod", master.deltas.power);
        master.deltas.defense = ReadNumberOr(*rec, "def_mod", master.deltas.defense);
        master.deltas.agility = ReadNumberOr(*rec, "agl_mod", master.deltas.agility);
        master.deltas.intelligence = ReadNumberOr(*rec, "intel_mod", master.deltas.intelligence);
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

core::StrID MasterRoster::MakeSkillStrID(u32 skill_id) {
    const Str key = "bof3.skill." + std::to_string(skill_id);
    return core::StrID{key};
}

systems::MasterSpec MasterRoster::ToSystemSpec(MasterId id) const {
    const MasterRecord& rec = Get(id);
    systems::MasterSpec spec{};
    spec.master_id = core::StrID{rec.slug};
    spec.name = rec.name.empty() ? Str{rec.slug} : rec.name;
    const auto add_bonus = [&](systems::StatKind stat, i32 delta) {
        if (delta == 0) return;
        spec.level_up_bonuses.push_back(systems::StatModifier{
            .source_id = spec.master_id,
            .stat = stat,
            .op = systems::ModifierOp::Flat,
            .value = static_cast<f64>(delta),
        });
    };
    add_bonus(systems::StatKind::MaxHp, rec.deltas.hp);
    add_bonus(systems::StatKind::MaxAp, rec.deltas.ap);
    add_bonus(systems::StatKind::Power, rec.deltas.power);
    add_bonus(systems::StatKind::Defense, rec.deltas.defense);
    add_bonus(systems::StatKind::Agility, rec.deltas.agility);
    add_bonus(systems::StatKind::Intelligence, rec.deltas.intelligence);
    for (u8 i = 0u; i < rec.milestone_count; ++i) {
        spec.lessons.push_back(systems::MasterLesson{
            .levels_required = static_cast<i64>(rec.milestones[i].levels_required),
            .skill_id = MakeSkillStrID(rec.milestones[i].skill_id),
        });
    }
    return spec;
}

void MasterRoster::Enroll(entt::registry& reg, entt::entity actor, MasterId id) const {
    if (actor == entt::null || !reg.valid(actor)) return;
    systems::EnrollMaster(reg, actor, core::StrID{Get(id).slug});
}

void MasterRoster::Quit(entt::registry& reg, entt::entity actor) {
    if (actor == entt::null || !reg.valid(actor)) return;
    if (auto* app = reg.try_get<systems::MasterApprenticeship>(actor)) {
        app->current_master = {};
        app->levels_under_master = 0;
    }
}

Opt<MasterId> MasterRoster::CurrentMaster(const entt::registry& reg, entt::entity actor) const noexcept {
    if (actor == entt::null || !reg.valid(actor)) return std::nullopt;
    const auto* app = reg.try_get<systems::MasterApprenticeship>(actor);
    if (app == nullptr || app->current_master.empty()) return std::nullopt;
    const auto* const it = std::ranges::find_if(
        m_records, [&app](const MasterRecord& m) { return core::StrID{m.slug} == app->current_master; });
    if (it == m_records.end()) return std::nullopt;
    return it->id;
}

void MasterRoster::ApplyDeltas(systems::BaseAttributes& base, const MasterStatDeltas& deltas,
                               bool vanilla_caps) noexcept {
    base.max_hp = ApplyDelta(base.max_hp, deltas.hp, 1, vanilla_caps);
    base.max_ap = ApplyDelta(base.max_ap, deltas.ap, 0, vanilla_caps);
    base.power = ApplyDelta(base.power, deltas.power, 1, vanilla_caps);
    base.defense = ApplyDelta(base.defense, deltas.defense, 1, vanilla_caps);
    base.agility = ApplyDelta(base.agility, deltas.agility, 1, vanilla_caps);
    base.intelligence = ApplyDelta(base.intelligence, deltas.intelligence, 1, vanilla_caps);
}

core::SmallVector<u32, kMaxMasterMilestones> MasterRoster::ApplyLevelUp(entt::registry& reg, entt::entity actor,
                                                                        bool vanilla_caps) const {
    core::SmallVector<u32, kMaxMasterMilestones> unlocked{};
    const auto master_id = CurrentMaster(reg, actor);
    if (!master_id.has_value()) return unlocked;
    const MasterRecord& rec = Get(*master_id);
    auto& app = reg.get_or_emplace<systems::MasterApprenticeship>(actor);
    ++app.levels_under_master;

    if (auto* base = reg.try_get<systems::BaseAttributes>(actor)) {
        ApplyDeltas(*base, rec.deltas, vanilla_caps);
        systems::MarkStatsDirty(reg, actor);
    }

    auto& book = reg.get_or_emplace<SkillBook>(actor);
    for (u8 i = 0u; i < rec.milestone_count; ++i) {
        const auto& milestone = rec.milestones[i];
        if (std::cmp_less(app.levels_under_master, milestone.levels_required)) continue;
        const core::StrID sid = MakeSkillStrID(milestone.skill_id);
        const bool already_learned = std::ranges::find(app.learned_skills, sid) != app.learned_skills.end();
        if (already_learned) continue;
        app.learned_skills.push_back(sid);
        (void)book.AddSkill(milestone.skill_id);
        unlocked.push_back(milestone.skill_id);
    }
    return unlocked;
}

SkillTransferResult MasterRoster::TransferSkillWithInk(entt::registry& reg, entt::entity from_actor,
                                                       entt::entity to_actor, u32 skill_id, u32& skill_ink_count) {
    SkillTransferResult out{.remaining_ink = skill_ink_count};
    if (skill_ink_count == 0u || skill_id == 0u) return out;
    if (from_actor == entt::null || to_actor == entt::null || from_actor == to_actor) return out;
    if (!reg.valid(from_actor) || !reg.valid(to_actor)) return out;
    auto* src = reg.try_get<SkillBook>(from_actor);
    if (src == nullptr || !src->HasSkill(skill_id)) return out;
    auto& dst = reg.get_or_emplace<SkillBook>(to_actor);
    if (dst.HasSkill(skill_id)) return out;
    if (!src->RemoveSkill(skill_id)) return out;
    (void)dst.AddSkill(skill_id);
    --skill_ink_count;
    out.transferred = true;
    out.skill_id = skill_id;
    out.remaining_ink = skill_ink_count;
    return out;
}

} // namespace bof3
