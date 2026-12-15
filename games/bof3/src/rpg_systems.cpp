#include <bof3/rpg_formulas.hpp>
#include <bof3/rpg_systems.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "save_diary.hpp"
#include "session.hpp"
#include "sprite.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <string>

namespace bof3 {

using engine::sim::LuauRuleContext;
using engine::sim::PrototypeDb;
using engine::sim::RuleStage;
using engine::sim::SimWorld;

namespace {

using engine::sim::PrototypeRecord;

f64 field(const PrototypeRecord& rec, StrView name, f64 fallback) {
    const auto it = rec.numbers.find(Str{name});
    if (it == rec.numbers.end() || !std::isfinite(it->second) || it->second < 0) return fallback;
    return it->second;
}

[[nodiscard]] bool contains_gene(Span<const StrView> genes, StrView target) noexcept {
    return std::ranges::any_of(genes, [target](StrView g) { return g == target; });
}

} // namespace

void register_rpg_pipelines(SimWorld& world) {
    register_game_pipelines(world);

    auto& form_pipe = world.rules().get_or_create<FormationContext>(kPipeFormationBonus);
    form_pipe.add_rule("bof3.base_formation"_id, RuleStage::Resolve, 10, [](FormationContext& ctx, bool&) {
        switch (ctx.kind) {
        case FormationKind::Attack:
            ctx.bonus =
                ctx.member_slot == 0 ? FormationBonus{1.25, 0.90, 1.00, 1.00} : FormationBonus{1.10, 0.95, 1.00, 1.00};
            break;
        case FormationKind::Defense:
            ctx.bonus = FormationBonus{0.90, 1.30, 0.95, 1.00};
            break;
        case FormationKind::Chain:
            ctx.bonus = FormationBonus{1.00, 1.00, 1.25, 1.00};
            break;
        case FormationKind::Refuge:
            ctx.bonus = FormationBonus{0.85, 1.15, 1.15, 1.00};
            break;
        case FormationKind::Magic:
            ctx.bonus = FormationBonus{0.95, 0.95, 1.00, 1.30};
            break;
        case FormationKind::Default:
        case FormationKind::Custom:
            ctx.bonus = FormationBonus{1.00, 1.00, 1.00, 1.00};
            break;
        }
    });

    (void)world.rules().get_or_create<LuauRuleContext>(kPipeAbilityCost);
    (void)world.rules().get_or_create<GeneFusionContext>(kPipeGeneFusion);
}

// --- RW-25: Party & Formations ---

void party_add_member(SimWorld& world, PartyRoster& roster, entt::entity member, bool to_active) {
    if (to_active) {
        roster.active.push_back(member);
        const i64 cap = evaluate_cap_rule(world, "bof3.party_limit"_id, static_cast<i64>(roster.active.size()));
        if (cap >= 0 && static_cast<usize>(cap) < roster.active.size()) {
            const entt::entity overflow = roster.active.back();
            roster.active.pop_back();
            roster.reserve.push_back(overflow);
        }
        return;
    }
    roster.reserve.push_back(member);
}

bool party_remove_member(PartyRoster& roster, entt::entity member) {
    if (const auto it = std::ranges::find(roster.active, member); it != roster.active.end()) {
        roster.active.erase(it);
        return true;
    }
    if (const auto it = std::ranges::find(roster.reserve, member); it != roster.reserve.end()) {
        roster.reserve.erase(it);
        return true;
    }
    return false;
}

bool party_swap_members(PartyRoster& roster, usize active_index, usize reserve_index) {
    if (active_index >= roster.active.size() || reserve_index >= roster.reserve.size()) return false;
    std::swap(roster.active[active_index], roster.reserve[reserve_index]);
    return true;
}

bool party_reorder_active(PartyRoster& roster, usize index_a, usize index_b) {
    if (index_a >= roster.active.size() || index_b >= roster.active.size()) return false;
    std::swap(roster.active[index_a], roster.active[index_b]);
    return true;
}

FormationBonus compute_formation_bonus(SimWorld& world, FormationKind kind, usize member_slot) {
    FormationContext ctx{kind, {}, member_slot, {}};
    (void)world.rules().get_or_create<FormationContext>(kPipeFormationBonus).execute(ctx);
    return ctx.bonus;
}

f64 formation_target_weight(FormationKind kind, usize member_slot, usize party_size) noexcept {
    if (party_size <= 1u) return 1.0;
    switch (kind) {
    case FormationKind::Attack:
        return member_slot == 0u ? 1.5 : 0.85;
    case FormationKind::Defense:
        return member_slot == 0u ? 1.8 : 0.65;
    case FormationKind::Refuge:
        return member_slot == 0u ? 1.6 : 0.5;
    case FormationKind::Default:
    case FormationKind::Chain:
    case FormationKind::Magic:
    case FormationKind::Custom:
        return 1.0;
    }
    return 1.0;
}

bool has_vital_item(const Inventory& inv, u64 vital_proto_id) noexcept {
    const auto it = inv.items.find(vital_proto_id);
    return it != inv.items.end() && it->second > 0;
}

u32 party_flag_mask(const SimWorld& world, const PartyRoster& roster) noexcept {
    u32 mask = 0u;
    const auto accumulate = [&](const std::vector<entt::entity>& members) {
        for (const entt::entity e : members) {
            if (!world.registry().valid(e)) continue;
            const auto* member = world.registry().try_get<MemberName>(e);
            if (!member) continue;
            const u32 idx = actor_index(member->name, 32u);
            if (idx < 32u) mask |= (u32{1} << idx);
        }
    };
    accumulate(roster.active);
    accumulate(roster.reserve);
    return mask;
}

usize party_active_size(const PartyRoster& roster) noexcept {
    return roster.active.size();
}

// --- RW-26: XP Curve & Level-Up Progression ---

i64 xp_required_for_level(u32 level, i64 base_xp_step) noexcept {
    if (level <= 1u) return 0;
    const u64 n = level - 1u;
    const auto steps = static_cast<i64>(n * (n + 1u) / 2u);
    if (base_xp_step <= 0) return 0;
    if (steps > std::numeric_limits<i64>::max() / base_xp_step) return std::numeric_limits<i64>::max();
    return base_xp_step * steps;
}

namespace {
i64 growth_value(const PrototypeRecord& rec, StrView name, i64 fallback = 0) {
    const auto value = field(rec, name, -1.0);
    return value < 0 || value >= 0x1p53 ? fallback : static_cast<i64>(value);
}

struct LevelGain {
    i64 required = 0;
    GrowthProfile stats;
    const PrototypeRecord* row = nullptr;
};

struct GrowthCurve {
    const PrototypeDb* catalog = nullptr;
    const PrototypeRecord* character = nullptr;

    LevelGain next(u32 level, const GrowthProfile& fallback) const {
        LevelGain gain{xp_required_for_level(level, fallback.base_xp_step), fallback};
        if (!character) return gain;
        const auto levels = growth_value(*character, "growth_levels");
        if (!levels || !std::in_range<u32>(levels)) return gain;
        const auto count = static_cast<u32>(levels);
        const auto* row = catalog->find("growth", character->id + "_" + std::to_string(std::min(level, count)));
        if (!row) return gain;
        gain.required = growth_value(*row, "exp", gain.required);
        if (level > count) {
            // Continue beyond the authored curve at the last nonzero EXP interval.
            const auto step = std::max<i64>(1, growth_value(*character, "growth_step", fallback.base_xp_step));
            if ((level - count) > (std::numeric_limits<i64>::max() - gain.required) / step)
                gain.required = std::numeric_limits<i64>::max();
            else
                gain.required += (level - count) * step;
            return gain;
        }
        gain.stats.hp_per_lv = growth_value(*row, "hp");
        gain.stats.ap_per_lv = growth_value(*row, "ap");
        gain.stats.pwr_per_lv = growth_value(*row, "pwr");
        gain.stats.def_per_lv = growth_value(*row, "def");
        gain.stats.agl_per_lv = growth_value(*row, "agl");
        gain.stats.intel_per_lv = growth_value(*row, "intel");
        gain.row = row;
        return gain;
    }
};

GrowthCurve growth_curve(const SimWorld& world, entt::entity actor, const PrototypeDb* prototypes) {
    if (!prototypes) return {};
    const auto* member = world.registry().try_get<MemberName>(actor);
    if (!member) return {};
    for (const auto& id : prototypes->ids("character")) {
        const auto* row = prototypes->find("character", id);
        const auto name = row->strings.find("name");
        if (name != row->strings.end() && name->second == member->name) return {prototypes, row};
    }
    return {};
}
} // namespace

i64 character_xp_for_level(const SimWorld& world, entt::entity actor, u32 level, const PrototypeDb& prototypes) {
    return growth_curve(world, actor, &prototypes).next(level, {}).required;
}

ExpProgress char_get_exp_progress(const SimWorld& world, entt::entity actor, const PrototypeDb* prototypes) {
    ExpProgress out{};
    if (!world.registry().valid(actor)) return out;
    const auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return out;
    const auto* prog = world.registry().try_get<CharacterProgression>(actor);

    const u32 level = std::max(1u, stats->level);
    const u32 next_level = level < std::numeric_limits<u32>::max() ? level + 1u : level;
    const i64 level_start =
        prototypes ? character_xp_for_level(world, actor, level, *prototypes) : xp_required_for_level(level);
    const i64 next_exp =
        prototypes ? character_xp_for_level(world, actor, next_level, *prototypes) : xp_required_for_level(next_level);
    const i64 current = prog ? prog->exp : 0;

    out.current_exp = current;
    out.level_start_exp = level_start;
    out.next_level_exp = std::max(level_start, next_exp);
    const f64 span = static_cast<f64>(out.next_level_exp) - static_cast<f64>(out.level_start_exp);
    if (span > 0.0) {
        const f64 frac = (static_cast<f64>(current) - static_cast<f64>(out.level_start_exp)) / span;
        out.ratio = static_cast<f32>(std::clamp(frac, 0.0, 1.0));
    } else {
        out.ratio = current >= out.next_level_exp ? 1.0f : 0.0f;
    }
    return out;
}

void char_clear_status(CharacterProgression* prog, bool clear_all) noexcept {
    if (prog == nullptr) return;
    if (clear_all) prog->poisoned = false;
    prog->confused = false;
    prog->blind = false;
    prog->asleep = false;
    prog->egg = false;
    prog->berserk = false;
}

void full_restore_actor(ActorStats& stats, CharacterProgression* prog) noexcept {
    stats.hp = stats.max_hp;
    stats.ap = stats.max_ap;
    char_clear_status(prog, true);
}

// --- RW-27: Inventory & Dynamic RelationStore Equipment ---

bool equip_item(SimWorld& world, entt::entity actor, StrId slot_id, u64 item_proto_id, Inventory& inv,
                const ItemCatalog& catalog, u32 actor_bit) {
    const ItemDef* def = catalog.find(item_proto_id);
    if (!def || (def->eligible_actor_mask & actor_bit) == 0u) return false;
    auto inv_it = inv.items.find(item_proto_id);
    if (inv_it == inv.items.end() || inv_it->second <= 0) return false;

    auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return false;

    // Check gear slot cap (uncapped by default; clamped to 6 under vanilla_caps.luau)
    const auto existing_it =
        std::ranges::find_if(stats->equipment, [slot_id](const EquipmentSlot& s) { return s.slot_id == slot_id; });
    if (existing_it == stats->equipment.end()) {
        const i64 allowed =
            evaluate_cap_rule(world, "bof3.gear_slot_limit"_id, static_cast<i64>(stats->equipment.size() + 1u));
        if (allowed >= 0 && static_cast<usize>(allowed) <= stats->equipment.size()) {
            return false;
        }
    } else {
        inv.items[existing_it->item_proto_id] += 1;
        // Returning equipment to the dense inventory can move the candidate.
        inv_it = inv.items.find(item_proto_id);
        existing_it->item_proto_id = item_proto_id;
    }

    if (existing_it == stats->equipment.end()) {
        stats->equipment.push_back(EquipmentSlot{slot_id, item_proto_id});
    }

    inv_it->second -= 1;
    if (inv_it->second == 0) inv.items.erase(inv_it);

    // Record dynamic RelationStore "EquippedIn" link
    const entt::entity item_entity = world.registry().create();
    world.relations().set_exclusive(actor, kRelEquippedIn, item_entity, slot_id);
    return true;
}

bool unequip_item(SimWorld& world, entt::entity actor, StrId slot_id, Inventory& inv) {
    auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return false;
    const auto it =
        std::ranges::find_if(stats->equipment, [slot_id](const EquipmentSlot& s) { return s.slot_id == slot_id; });
    if (it == stats->equipment.end()) return false;

    inv.items[it->item_proto_id] += 1;
    stats->equipment.erase(it);
    (void)world.relations().clear_exclusive(actor, kRelEquippedIn, slot_id);
    return true;
}

EquipStatDiff preview_equip_stats(SimWorld& world, entt::entity actor, StrId slot_id, u64 candidate_proto_id,
                                  const ItemCatalog& catalog) {
    const auto* stats = world.registry().try_get<ActorStats>(actor);
    const ItemDef* next_def = catalog.find(candidate_proto_id);
    if (!stats || !next_def) return {};

    EquipStatDiff diff{next_def->hp_bonus, next_def->pwr_bonus, next_def->def_bonus, next_def->agl_bonus,
                       next_def->intel_bonus};
    const auto it =
        std::ranges::find_if(stats->equipment, [slot_id](const EquipmentSlot& s) { return s.slot_id == slot_id; });
    if (it != stats->equipment.end()) {
        if (const ItemDef* cur_def = catalog.find(it->item_proto_id)) {
            diff.delta_hp -= cur_def->hp_bonus;
            diff.delta_pwr -= cur_def->pwr_bonus;
            diff.delta_def -= cur_def->def_bonus;
            diff.delta_agl -= cur_def->agl_bonus;
            diff.delta_intel -= cur_def->intel_bonus;
        }
    }
    return diff;
}

ActorStats compute_effective_stats(SimWorld& world, entt::entity actor, const ItemCatalog& catalog,
                                   FormationKind formation, usize party_slot) {
    const auto* base = world.registry().try_get<ActorStats>(actor);
    if (!base) return {};

    ActorStats out = *base;
    for (const EquipmentSlot& slot : base->equipment) {
        if (const ItemDef* def = catalog.find(slot.item_proto_id)) {
            out.max_hp += def->hp_bonus;
            out.pwr += def->pwr_bonus;
            out.def += def->def_bonus;
            out.agl += def->agl_bonus;
            out.intel += def->intel_bonus;
        }
    }

    const FormationBonus fb = compute_formation_bonus(world, formation, party_slot);
    out.pwr = static_cast<i64>(std::llround(static_cast<f64>(out.pwr) * fb.pwr_mult));
    out.def = static_cast<i64>(std::llround(static_cast<f64>(out.def) * fb.def_mult));
    out.agl = static_cast<i64>(std::llround(static_cast<f64>(out.agl) * fb.agl_mult));
    out.intel = static_cast<i64>(std::llround(static_cast<f64>(out.intel) * fb.intel_mult));
    apply_caps_to_actor(world, out);
    return out;
}

void char_rebuild_stats(SimWorld& world, entt::entity actor, const ItemCatalog& catalog, FormationKind formation,
                        usize party_slot) {
    if (!world.registry().valid(actor)) return;
    auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return;
    const ActorStats effective = compute_effective_stats(world, actor, catalog, formation, party_slot);
    stats->max_hp = std::max<i64>(1, stats->max_hp);
    stats->max_ap = std::max<i64>(0, stats->max_ap);
    const i64 clamped_hp = std::clamp<i64>(stats->hp, 0, std::max<i64>(1, effective.max_hp));
    const i64 clamped_ap = std::clamp<i64>(stats->ap, 0, std::max<i64>(0, effective.max_ap));
    apply_caps_to_actor(world, *stats);
    stats->hp = std::clamp<i64>(clamped_hp, 0, std::max<i64>(1, effective.max_hp));
    stats->ap = std::clamp<i64>(clamped_ap, 0, std::max<i64>(0, effective.max_ap));
}

// --- RW-28: Abilities & Magic Book ---

bool learn_ability(AbilityBook& book, u64 ability_id) {
    if (has_ability(book, ability_id)) return false;
    book.learned_ids.push_back(ability_id);
    return true;
}

bool forget_ability(AbilityBook& book, u64 ability_id) {
    const auto it = std::ranges::find(book.learned_ids, ability_id);
    if (it == book.learned_ids.end()) return false;
    book.learned_ids.erase(it);
    return true;
}

bool has_ability(const AbilityBook& book, u64 ability_id) noexcept {
    return std::ranges::find(book.learned_ids, ability_id) != book.learned_ids.end();
}

i64 effective_ability_ap_cost(SimWorld& world, const AbilityDef& def) {
    return std::max<i64>(0, evaluate_cap_rule(world, kPipeAbilityCost, def.ap_cost));
}

bool can_use_ability(SimWorld& world, const ActorStats& stats, const AbilityBook& book, const AbilityDef& def,
                     bool in_battle) {
    if (!has_ability(book, def.id)) return false;
    if (in_battle && def.usability == AbilityUsability::FieldOnly) return false;
    if (!in_battle && def.usability == AbilityUsability::BattleOnly) return false;
    return stats.ap >= effective_ability_ap_cost(world, def);
}

usize count_party_ability(const SimWorld& world, const PartyRoster& roster, u64 ability_id) {
    usize count = 0;
    for (const entt::entity e : roster.active) {
        if (const auto* book = world.registry().try_get<AbilityBook>(e);
            book != nullptr && has_ability(*book, ability_id)) {
            ++count;
        }
    }
    for (const entt::entity e : roster.reserve) {
        if (const auto* book = world.registry().try_get<AbilityBook>(e);
            book != nullptr && has_ability(*book, ability_id)) {
            ++count;
        }
    }
    return count;
}

// --- RW-29: Masters Apprenticeship ---

void MasterCatalog::register_defaults() {
    register_master(MasterDef{"bunyan", 2, -2, 2, 1, 0, -2, {{2u, 2001u}, {5u, 2002u}, {8u, 2003u}}});
    register_master(MasterDef{"mygas", -1, 2, -1, -1, 0, 2, {{2u, 2011u}, {5u, 2012u}, {8u, 2013u}}});
    register_master(MasterDef{"dlonzo", -1, -1, 1, -1, 2, 0, {{2u, 2021u}, {5u, 2022u}}});
    register_master(MasterDef{"fahl", 4, 0, 1, 3, -3, -3, {{4u, 2031u}, {8u, 2032u}}});
    register_master(MasterDef{"durandal", 0, 0, 0, 0, 0, 0, {{2u, 2041u}, {4u, 2042u}}});
    register_master(MasterDef{"giotto", 4, 3, 1, 1, -1, -1, {{2u, 2051u}, {5u, 2052u}}});
}

void MasterCatalog::register_master(MasterDef def) {
    const Str key = def.id;
    masters.insert_or_assign(key, std::move(def));
}

void MasterCatalog::sync_from_prototypes(const PrototypeDb& prototypes) {
    for (const auto& id : prototypes.ids("master")) {
        const auto* rec = prototypes.find("master", id);
        MasterDef def{};
        def.id = rec->id;
        auto num = [&](StrView k) -> i64 {
            const auto it = rec->numbers.find(Str(k));
            return it == rec->numbers.end() ? 0 : static_cast<i64>(std::llround(it->second));
        };
        def.hp_mod = num("hp_mod");
        def.ap_mod = num("ap_mod");
        def.pwr_mod = num("pwr_mod");
        def.def_mod = num("def_mod");
        def.agl_mod = num("agl_mod");
        def.intel_mod = num("intel_mod");
        for (usize i = 0;; ++i) {
            const auto suffix = i == 0 ? Str{} : "_" + std::to_string(i);
            const i64 level = num("milestone_level" + suffix);
            const i64 skill = num("milestone_skill" + suffix);
            if (level <= 0 || !std::in_range<u32>(level) || skill <= 0) break;
            def.milestone_skills.emplace_back(static_cast<u32>(level), static_cast<u64>(skill));
        }
        register_master(std::move(def));
    }
}

const MasterDef* MasterCatalog::find(StrView id) const noexcept {
    const auto it = masters.find(Str(id));
    return it == masters.end() ? nullptr : &it->second;
}

void apprentice_to_master(SimWorld& world, entt::entity actor, entt::entity master_entity, StrView master_id) {
    world.relations().set_exclusive(actor, kRelApprenticeOf, master_entity);
    world.registry().emplace_or_replace<Apprenticeship>(actor, Apprenticeship{Str(master_id), 0u, {}});
}

u32 grant_experience(SimWorld& world, entt::entity actor, i64 xp_gain, const GrowthProfile& growth,
                     const MasterCatalog& masters, const PrototypeDb* prototypes) {
    if (xp_gain <= 0) return 0;
    auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return 0;

    auto& prog = world.registry().get_or_emplace<CharacterProgression>(actor);
    prog.exp = std::min(prog.exp, std::numeric_limits<i64>::max() - xp_gain) + xp_gain;

    const MasterDef* master = nullptr;
    auto* app = world.registry().try_get<Apprenticeship>(actor);
    if (app != nullptr) {
        master = masters.find(app->master_id);
    }

    u32 gained = 0;
    const auto curve = growth_curve(world, actor, prototypes);
    while (stats->level < std::numeric_limits<u32>::max()) {
        const auto gain = curve.next(stats->level + 1, growth);
        if (prog.exp < gain.required) break;
        const i64 capped_next =
            evaluate_cap_rule(world, "bof3.stat_clamp_level"_id, static_cast<i64>(stats->level) + 1);
        if (std::cmp_less_equal(capped_next, stats->level)) break;

        stats->level += 1u;
        ++gained;

        const auto increase = [](i64 base, i64 modifier) { return std::max<i64>(0, base + modifier); };
        stats->max_hp += increase(gain.stats.hp_per_lv, master ? master->hp_mod : 0);
        // Char_ApplyLevelUps raises capacity without restoring spent HP or AP.
        stats->max_ap += increase(gain.stats.ap_per_lv, master ? master->ap_mod : 0);
        stats->pwr += increase(gain.stats.pwr_per_lv, master ? master->pwr_mod : 0);
        stats->def += increase(gain.stats.def_per_lv, master ? master->def_mod : 0);
        stats->agl += increase(gain.stats.agl_per_lv, master ? master->agl_mod : 0);
        stats->intel += increase(gain.stats.intel_per_lv, master ? master->intel_mod : 0);

        if (gain.row) {
            for (usize i = 0;; ++i) {
                const auto skill = growth_value(*gain.row, "skill_" + std::to_string(i));
                if (!skill) break;
                learn_ability(world.registry().get_or_emplace<AbilityBook>(actor), static_cast<u64>(skill));
            }
        }

        if (app != nullptr && master != nullptr) {
            app->levels_gained += 1u;
            for (const auto& [req_lv, skill_id] : master->milestone_skills) {
                if (app->levels_gained >= req_lv &&
                    std::ranges::find(app->claimed_skills, skill_id) == app->claimed_skills.end()) {
                    app->claimed_skills.push_back(skill_id);
                    auto& book = world.registry().get_or_emplace<AbilityBook>(actor);
                    (void)learn_ability(book, skill_id);
                }
            }
        }
    }

    apply_caps_to_actor(world, *stats);
    return gained;
}

// --- RW-30: Skill Ink Bank ---

bool record_skill_with_ink(const AbilityBook& book, SkillInkBank& bank, Inventory& inv, u64 skill_id,
                           u64 skill_ink_proto_id) {
    if (!has_ability(book, skill_id)) return false;
    auto it = inv.items.find(skill_ink_proto_id);
    if (it == inv.items.end() || it->second <= 0) return false;

    it->second -= 1;
    if (it->second == 0) inv.items.erase(it);
    bank.stored_skills.insert(skill_id);
    return true;
}

bool inoculate_skill(AbilityBook& target_book, const SkillInkBank& bank, u64 skill_id) {
    if (!bank.stored_skills.contains(skill_id)) return false;
    return learn_ability(target_book, skill_id);
}

// --- RW-31: Dragon Genes & Fusion Matrix ---

void DragonGeneBank::unlock(StrView gene_id) {
    if (!has(gene_id)) unlocked_genes.emplace_back(gene_id);
}

bool DragonGeneBank::has(StrView gene_id) const noexcept {
    return std::ranges::any_of(unlocked_genes, [gene_id](const Str& g) { return g == gene_id; });
}

namespace {
void grant_form_skills(DragonFormResult& form, const PrototypeRecord& rec) {
    for (usize i = 0;; ++i) {
        const auto id = field(rec, "skill_" + std::to_string(i), 0);
        if (!id || id >= 0x1p53) break;
        const auto skill = static_cast<u64>(id);
        if (!std::ranges::contains(form.granted_abilities, skill)) form.granted_abilities.push_back(skill);
    }
}

bool matches_splice(const PrototypeRecord& form, Span<const StrView> genes) {
    for (usize i = 0;; ++i) {
        const auto key = form.strings.find("gene_" + std::to_string(i));
        if (key == form.strings.end()) return i != 0;
        if (!contains_gene(genes, key->second)) return false;
    }
}

// Battle_PickFormation (battle_gene_menu.c, enhanced 96da8fd7c). The row
// depends on both other living characters, regardless of party order.
const PrototypeRecord* hybrid_form(const PrototypeDb& catalog, Span<const StrView> genes, StrView first,
                                   StrView second) {
    const auto pair = [&](StrView a, StrView b) { return (a == first && b == second) || (a == second && b == first); };
    const auto variant = [&](usize row, StrView modifier) {
        return catalog.find("dragon_splice", "hybrid_" + std::to_string(row + contains_gene(genes, modifier)));
    };
    if (pair("Nina", "Garr") || pair("Nina", "Peco")) return variant(0, "eldritch");
    if (pair("Peco", "Garr") || pair("Peco", "Rei")) return variant(2, "shadow");
    if (pair("Rei", "Momo") || pair("Rei", "Nina")) return variant(6, "force");
    if (pair("Momo", "Nina") || pair("Momo", "Peco")) return variant(8, "question");
    return nullptr;
}

const PrototypeRecord* find_splice(const PrototypeDb& prototypes, Span<const StrView> genes, StrView first,
                                   StrView second) {
    // Battle_PickGeneFormRow scans menu order. Row six redirects to Fusion.
    const PrototypeRecord* match = nullptr;
    for (const auto& id : prototypes.ids("dragon_splice")) {
        const auto* form = prototypes.find("dragon_splice", id);
        if (form->id == "hybrid" || !matches_splice(*form, genes)) continue;
        if (!match || field(*form, "index", 0) < field(*match, "index", 0)) match = form;
    }
    if ((!match || field(*match, "index", 0) > 10) && contains_gene(genes, "fusion") && !first.empty() &&
        !second.empty()) {
        // Garr with Rei or Momo returns zero, continuing to later recipes.
        if (const auto* hybrid = hybrid_form(prototypes, genes, first, second)) return hybrid;
        if (first != "Garr" && second != "Garr") return nullptr;
        const auto ally = first == "Garr" ? second : first;
        if (ally != "Rei" && ally != "Momo") return nullptr;
    }
    return match;
}

// Battle_RebuildFormAffinities, D_800B4D7C. Elemental opposites cancel
// before Reverse and Thorn. The last four channels select the form and skills.
using Affinities = std::array<int, 14>;
Affinities affinities(const PrototypeDb& catalog, Span<const StrView> genes, engine::core::Xoshiro256PlusPlus* rng) {
    // Flame, Frost, Thunder, Shadow, Radiance, Force, Defender, Eldritch,
    // Miracle, Gross. Only these ten rows have additive effects.
    static constexpr std::array<Affinities, 10> effects{{
        {1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0},
        {-1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0},
        {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0},
        {0, 0, 0, 1, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0},
        {0, 0, 0, -1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0},
        {0, 0, 0, 0, 0, -1, 1, 0, 1, 0, 1, 1, 0, 0},
        {0, 0, 0, 0, 0, 1, 0, 1, -1, 0, 1, 0, 1, 0},
        {0, 0, 0, 0, 0, 0, -1, 0, 0, 1, 1, 0, 0, 0},
        {0, 0, 0, 0, 0, 1, 1, 1, -1, 0, 0, 0, 0, 1},
        {0, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0},
    }};
    Affinities values{};
    for (const auto id : genes) {
        const auto* gene = catalog.find("dragon_gene", id);
        if (!gene) continue;
        const auto index = growth_value(*gene, "index", -1);
        if (index < 0 || std::cmp_greater_equal(index, effects.size())) continue;
        const auto& row = effects[static_cast<usize>(index)];
        for (usize i = 0; i < values.size(); ++i) values[i] += row[i];
    }
    if (contains_gene(genes, "reverse"))
        for (usize i = 0; i < 10; ++i) values[i] = -values[i];
    if (contains_gene(genes, "thorn"))
        for (auto& value : values) value *= 2;
    if (contains_gene(genes, "mutant") && rng) {
        for (auto& value : values) {
            const bool change = value ? (rng->next_u32() & 1u) != 0 : rng->next_u32() % 10 == 0;
            if (change) value += (rng->next_u32() & 1u) ? 1 : -1;
        }
    }
    return values;
}

StrView basic_form(const Affinities& values) {
    if (values[13] > 0) return "behemoth";
    if (values[11] > 0) return "warrior";
    return values[10] >= 2 ? "dragon" : "whelp";
}

void apply_affinities(DragonFormResult& result, const Affinities& values) {
    constexpr std::array<u8, 5> elemental{0, 1, 2, 6, 7};
    constexpr std::array<u8, 5> shadow{2, 2, 2, 5, 6};
    constexpr std::array<u8, 5> radiance{4, 4, 5, 6, 7};
    const auto rank = [&](usize i) { return static_cast<usize>(std::clamp(values[i], -2, 2) + 2); };
    const std::array stats{&result.hp_mult, &result.pwr_mult, &result.def_mult, &result.agl_mult, &result.intel_mult};
    for (usize i = 0; i < stats.size(); ++i) {
        const auto bonus = dragon_affinity_bonus(static_cast<i8>(std::clamp(values[i + 5], -127, 127)));
        const f64 percent = *stats[i] * 10.0 + static_cast<f64>(bonus);
        if (i == 0)
            *stats[i] = percent > 0.0 ? percent / 10.0 : 0.01;
        else
            *stats[i] = percent > 0.0 ? percent / 10.0 : 0.0;
    }
    result.affinity_ranks = {elemental[rank(0)], elemental[rank(1)], elemental[rank(2)], 2, 2, radiance[rank(4)], 2,
                             shadow[rank(3)],    shadow[rank(3)]};
}

// Battle_BuildGeneActionList and Battle_AppendComboIds. Nine distinct
// attacks fit before Revert. Additional combos use D_800B4EB0 rows 5..14.
void grant_combo_skills(DragonFormResult& result, const PrototypeDb& catalog, const Affinities& values) {
    constexpr auto elements = std::to_array<StrView>({"flame", "frost", "thunder", "shadow", "radiance"});
    constexpr std::array<u64, 5> spells{93, 96, 99, 106, 77};
    auto& skills = result.granted_abilities;
    const auto append = [&](u64 id) {
        if (!std::ranges::contains(skills, id)) skills.push_back(id);
    };
    for (usize i = 0; i < elements.size(); ++i) {
        if (values[i] <= 0) continue;
        if (const auto* gene = catalog.find("dragon_gene", elements[i])) grant_form_skills(result, *gene);
        if (result.splice_id == "whelp") result.form_id = Str(elements[i]) + "_whelp";
        if (values[9] > 0) append(spells[i]);
        if (i == 0 && values[3] > 0) append(55);
    }
    if (values[12] > 0) append(26);
    if (values[11] > 0) append(39);
    if (values[9] > 0) {
        append(115);
        append(72);
        append(73);
    }
    if (skills.size() > 9) skills.resize(9);
}

DragonFormResult splice_form(const PrototypeDb& catalog, const PrototypeRecord& form, const Affinities* values) {
    DragonFormResult result;
    result.form_id = form.id.starts_with("hybrid_") ? "hybrid" : form.id;
    result.splice_id = form.id;
    result.hp_mult = field(form, "hp_mult", 1.0);
    result.pwr_mult = field(form, "pwr_mult", 1.0);
    result.def_mult = field(form, "def_mult", 1.0);
    result.agl_mult = field(form, "agl_mult", 1.0);
    result.intel_mult = field(form, "intel_mult", 1.0);
    grant_form_skills(result, form);
    if (values) {
        apply_affinities(result, *values);
        grant_combo_skills(result, catalog, *values);
    }
    result.granted_abilities.push_back(217); // Revert
    return result;
}

} // namespace

DragonFormResult fuse_dragon_genes(SimWorld& world, const PrototypeDb* prototypes, Span<const StrView> genes,
                                   StrView companion, StrView second, engine::core::Xoshiro256PlusPlus* rng) {
    DragonFormResult res{"whelp", 1.25, 1.25, 1.15, 1.10, {3001u}, false};
    if (genes.empty()) return res;

    // A mod-supplied gene can override the standard splicing recipes.
    if (prototypes != nullptr) {
        for (const StrView g : genes) {
            if (const auto* proto = prototypes->find("dragon_gene", g)) {
                if (proto->flags.contains("base") && proto->flags.at("base")) continue;
                res.form_id = "custom_" + proto->id;
                res.hp_mult = field(*proto, "hp_mult", 2.0);
                res.pwr_mult = field(*proto, "pwr_mult", 2.5);
                res.def_mult = field(*proto, "def_mult", 1.8);
                res.agl_mult = field(*proto, "agl_mult", 1.6);
                res.intel_mult = field(*proto, "intel_mult", 1.0);
                res.granted_abilities.clear();
                grant_form_skills(res, *proto);
                res.custom_mod_form = true;
                break;
            }
        }
    }

    if (prototypes && !res.custom_mod_form && prototypes->count("dragon_splice")) {
        if (const auto* special = find_splice(*prototypes, genes, companion, second)) {
            res = splice_form(*prototypes, *special, nullptr);
        } else {
            const auto values = affinities(*prototypes, genes, rng);
            if (const auto* basic = prototypes->find("dragon_splice", basic_form(values)))
                res = splice_form(*prototypes, *basic, &values);
        }
    } else if (!res.custom_mod_form) {
        // The standalone developer area can exercise fusion without a disc.
        if (contains_gene(genes, "infinity") && contains_gene(genes, "trance") && contains_gene(genes, "radiance")) {
            res = DragonFormResult{"kaiser_controlled", 2.50, 2.50, 2.20, 1.80, {3101u, 3102u, 3103u}, false};
        } else if (contains_gene(genes, "infinity")) {
            res = DragonFormResult{"kaiser_berserk", 2.20, 2.40, 2.00, 1.60, {3101u, 3102u}, false};
        } else if (contains_gene(genes, "force") && contains_gene(genes, "gross")) {
            res = DragonFormResult{"behemoth", 2.40, 2.10, 1.80, 0.70, {3021u}, false};
        } else if (contains_gene(genes, "force") && contains_gene(genes, "eldritch")) {
            res = DragonFormResult{"myrmidon", 1.60, 2.20, 1.50, 1.40, {3031u}, false};
        } else if (contains_gene(genes, "miracle") && contains_gene(genes, "trance")) {
            res = DragonFormResult{"pygmy", 1.10, 1.40, 1.20, 1.90, {3041u}, false};
        } else if (contains_gene(genes, "flame")) {
            res = DragonFormResult{"flame_whelp", 1.35, 1.45, 1.20, 1.15, {3011u}, false};
        } else if (contains_gene(genes, "frost")) {
            res = DragonFormResult{"frost_whelp", 1.35, 1.40, 1.25, 1.15, {3012u}, false};
        } else if (contains_gene(genes, "thunder")) {
            res = DragonFormResult{"thunder_whelp", 1.30, 1.40, 1.15, 1.35, {3013u}, false};
        } else if (contains_gene(genes, "force")) {
            res = DragonFormResult{"warrior", 1.50, 1.75, 1.40, 1.10, {3014u}, false};
        }
    }

    GeneFusionContext gctx{genes, std::move(res)};
    (void)world.rules().get_or_create<GeneFusionContext>(kPipeGeneFusion).execute(gctx);
    return gctx.result;
}

// --- RW-33: Shops & Inns ---

bool shop_buy_item_checked(SimWorld& world, Inventory& inv, ShopStock& shop, ShopMode mode, u64 proto_id, i64 qty) {
    if (mode == ShopMode::SellOnly) return false;
    return shop_buy_item(world, inv, shop, proto_id, qty);
}

bool inn_rest(SimWorld& world, PartyRoster& roster, Inventory& inv, i64 price_per_member) {
    const i64 total_members = static_cast<i64>(roster.active.size() + roster.reserve.size());
    if (total_members && price_per_member > std::numeric_limits<i64>::max() / total_members) return false;
    return inn_rest_for_total(world, roster, inv, std::max<i64>(0, price_per_member) * total_members);
}

bool inn_rest_for_total(SimWorld& world, PartyRoster& roster, Inventory& inv, i64 cost) {
    if (cost < 0 || inv.zenny < cost) return false;
    inv.zenny -= cost;

    auto restore_list = [&](const std::vector<entt::entity>& list) {
        for (const entt::entity e : list) {
            if (auto* st = world.registry().try_get<ActorStats>(e)) {
                full_restore_actor(*st, world.registry().try_get<CharacterProgression>(e));
            }
        }
    };
    restore_list(roster.active);
    restore_list(roster.reserve);
    return true;
}

// --- RW-35: Versioned Uncapped SaveDiary ---

namespace {

// Encodes reserve party members inside SaveBlob::mod_saves so direct SaveDiary captures
// preserve reserve members without altering SaveDiary's public fields or v6 wire layout.
constexpr StrView kReservePartyModSaveKey = "__bof3.reserve_party";

Str serialize_reserve_party(const SimWorld& world, const std::vector<entt::entity>& reserve) {
    using foundation::base::append_le;
    std::vector<entt::entity> valid_reserve;
    valid_reserve.reserve(reserve.size());
    const auto& reg = world.registry();
    for (const entt::entity e : reserve) {
        if (reg.valid(e) && reg.all_of<ActorStats>(e)) valid_reserve.push_back(e);
    }
    if (valid_reserve.empty()) return {};

    std::vector<byte> buf;
    const auto put_u8 = [&](u8 v) { append_le(buf, v); };
    const auto put_u32 = [&](u32 v) { append_le(buf, v); };
    const auto put_u64 = [&](u64 v) { append_le(buf, v); };
    const auto put_i64 = [&](i64 v) { append_le(buf, std::bit_cast<u64>(v)); };
    const auto put_str = [&](StrView s) {
        put_u32(static_cast<u32>(s.size()));
        buf.append_range(std::as_bytes(std::span{s}));
    };

    put_u32(1u);
    put_u32(static_cast<u32>(valid_reserve.size()));
    for (const entt::entity e : valid_reserve) {
        const auto& st = reg.get<ActorStats>(e);
        put_i64(st.hp);
        put_i64(st.max_hp);
        put_i64(st.ap);
        put_i64(st.max_ap);
        put_i64(st.pwr);
        put_i64(st.def);
        put_i64(st.agl);
        put_i64(st.intel);
        put_u32(st.level);
        put_u32(static_cast<u32>(st.equipment.size()));
        for (const auto& eq : st.equipment) {
            put_u64(eq.slot_id.hash);
            put_u64(eq.item_proto_id);
        }

        const auto* name = reg.try_get<MemberName>(e);
        put_u8(name ? 1u : 0u);
        if (name) {
            put_str(name->name);
            put_str(name->alias);
        }

        const auto* prog = reg.try_get<CharacterProgression>(e);
        put_u8(prog ? 1u : 0u);
        if (prog) {
            put_i64(prog->exp);
            const u8 status_bits =
                static_cast<u8>((prog->poisoned ? 1u : 0u) | (prog->confused ? 2u : 0u) | (prog->blind ? 4u : 0u) |
                                (prog->asleep ? 8u : 0u) | (prog->egg ? 16u : 0u) | (prog->berserk ? 32u : 0u));
            put_u8(status_bits);
        }

        const auto* book = reg.try_get<AbilityBook>(e);
        put_u8(book ? 1u : 0u);
        if (book) {
            put_u32(static_cast<u32>(book->learned_ids.size()));
            for (const u64 sid : book->learned_ids) put_u64(sid);
        }

        const auto* app = reg.try_get<Apprenticeship>(e);
        put_u8(app ? 1u : 0u);
        if (app) {
            put_str(app->master_id);
            put_u32(app->levels_gained);
            put_u32(static_cast<u32>(app->claimed_skills.size()));
            for (const u64 sid : app->claimed_skills) put_u64(sid);
        }
    }
    return {reinterpret_cast<const char*>(buf.data()), buf.size()};
}

bool deserialize_reserve_party(SimWorld& world, StrView payload, std::vector<entt::entity>& out_reserve) {
    foundation::base::byte_reader in(std::as_bytes(std::span{payload}));
    const auto get_u8 = [&](u8& v) {
        const auto r = in.le<u8>();
        if (!r) return false;
        v = *r;
        return true;
    };
    const auto get_u32 = [&](u32& v) {
        const auto r = in.le<u32>();
        if (!r) return false;
        v = *r;
        return true;
    };
    const auto get_u64 = [&](u64& v) {
        const auto r = in.le<u64>();
        if (!r) return false;
        v = *r;
        return true;
    };
    const auto get_i64 = [&](i64& v) {
        u64 bits = 0;
        if (!get_u64(bits)) return false;
        v = std::bit_cast<i64>(bits);
        return true;
    };
    const auto get_str = [&](Str& s) {
        u32 len = 0;
        if (!get_u32(len)) return false;
        const auto chunk = in.take(len);
        if (!chunk) return false;
        s.assign(reinterpret_cast<const char*>(chunk->data()), len);
        return true;
    };

    u32 version = 0;
    u32 count = 0;
    if (!get_u32(version) || version != 1u || !get_u32(count)) return false;

    auto& reg = world.registry();
    out_reserve.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        ActorStats st{};
        u32 eq_count = 0;
        if (!get_i64(st.hp) || !get_i64(st.max_hp) || !get_i64(st.ap) || !get_i64(st.max_ap) || !get_i64(st.pwr) ||
            !get_i64(st.def) || !get_i64(st.agl) || !get_i64(st.intel) || !get_u32(st.level) || !get_u32(eq_count) ||
            eq_count > in.remaining() / (sizeof(u64) * 2u)) {
            return false;
        }
        st.equipment.reserve(eq_count);
        for (u32 j = 0; j < eq_count; ++j) {
            EquipmentSlot slot{};
            if (!get_u64(slot.slot_id.hash) || !get_u64(slot.item_proto_id)) return false;
            st.equipment.push_back(slot);
        }

        u8 has_name = 0;
        if (!get_u8(has_name)) return false;
        Opt<MemberName> name;
        if (has_name) {
            name.emplace();
            if (!get_str(name->name) || !get_str(name->alias)) return false;
        }

        u8 has_prog = 0;
        if (!get_u8(has_prog)) return false;
        Opt<CharacterProgression> prog;
        if (has_prog) {
            u8 bits = 0;
            prog.emplace();
            if (!get_i64(prog->exp) || !get_u8(bits)) return false;
            prog->poisoned = (bits & 1u) != 0u;
            prog->confused = (bits & 2u) != 0u;
            prog->blind = (bits & 4u) != 0u;
            prog->asleep = (bits & 8u) != 0u;
            prog->egg = (bits & 16u) != 0u;
            prog->berserk = (bits & 32u) != 0u;
        }

        u8 has_book = 0;
        if (!get_u8(has_book)) return false;
        Opt<AbilityBook> book;
        if (has_book) {
            u32 skill_count = 0;
            if (!get_u32(skill_count) || skill_count > in.remaining() / sizeof(u64)) return false;
            book.emplace();
            book->learned_ids.reserve(skill_count);
            for (u32 j = 0; j < skill_count; ++j) {
                u64 sid = 0;
                if (!get_u64(sid)) return false;
                book->learned_ids.push_back(sid);
            }
        }

        u8 has_app = 0;
        if (!get_u8(has_app)) return false;
        Opt<Apprenticeship> app;
        if (has_app) {
            u32 claimed_count = 0;
            app.emplace();
            if (!get_str(app->master_id) || !get_u32(app->levels_gained) || !get_u32(claimed_count) ||
                claimed_count > in.remaining() / sizeof(u64)) {
                return false;
            }
            app->claimed_skills.reserve(claimed_count);
            for (u32 j = 0; j < claimed_count; ++j) {
                u64 sid = 0;
                if (!get_u64(sid)) return false;
                app->claimed_skills.push_back(sid);
            }
        }

        const entt::entity e = reg.create();
        reg.emplace<ActorStats>(e, std::move(st));
        for (const auto& eq : reg.get<ActorStats>(e).equipment) {
            world.relations().set_exclusive(e, kRelEquippedIn, reg.create(), eq.slot_id);
        }
        if (name) reg.emplace<MemberName>(e, std::move(*name));
        if (prog) reg.emplace<CharacterProgression>(e, *prog);
        if (book) reg.emplace<AbilityBook>(e, std::move(*book));
        if (app && !app->master_id.empty()) {
            reg.emplace<Apprenticeship>(e, std::move(*app));
            world.relations().set_exclusive(e, kRelApprenticeOf, reg.create());
        }
        out_reserve.push_back(e);
    }
    return in.remaining() == 0;
}

} // namespace

u64 compute_save_diary_checksum(const SaveDiary& save) noexcept {
    using foundation::base::fnv1a64_mix_u64;
    u64 h = foundation::base::fnv1a64_offset_basis;
    h = fnv1a64_mix_u64(h, save.schema_version);
    h = foundation::base::fnv1a64_update(h, std::span{save.slice.area_id});
    h = fnv1a64_mix_u64(h, static_cast<u64>(save.slice.zenny));
    h = fnv1a64_mix_u64(h, static_cast<u64>(save.formation));
    h = fnv1a64_mix_u64(h, save.skill_notes.size());
    for (const u64 sid : save.skill_notes) h = fnv1a64_mix_u64(h, sid);
    h = fnv1a64_mix_u64(h, save.dragon_genes.size());
    for (const Str& g : save.dragon_genes) h = foundation::base::fnv1a64_update(h, std::span{g});
    return h;
}

SaveDiary capture_save_diary(const SimWorld& world, const FieldArea& area, const PartyRoster& roster,
                             const Inventory& inv, const SkillInkBank& notes, const DragonGeneBank& genes) {
    Party flat_party{};
    flat_party.members = roster.active;
    SaveDiary save{};
    save.schema_version = kSemanticSaveSchemaVersion;
    save.slice = capture_party_state(world, area, flat_party, inv);
    for (const auto& [key, bytes] : world.mod_saves().blobs) {
        save.slice.mod_saves.emplace(
            key, Str(bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }
    if (!roster.reserve.empty()) {
        if (Str encoded = serialize_reserve_party(world, roster.reserve); !encoded.empty()) {
            save.slice.mod_saves.insert_or_assign(Str{kReservePartyModSaveKey}, std::move(encoded));
        }
    }
    save.formation = roster.formation;

    save.skill_notes.assign(notes.stored_skills.begin(), notes.stored_skills.end());
    std::ranges::sort(save.skill_notes);
    save.dragon_genes = genes.unlocked_genes;

    for (const entt::entity e : roster.active) {
        const auto* app = world.registry().try_get<Apprenticeship>(e);
        save.apprenticeships.push_back(app ? *app : Apprenticeship{});
    }
    save.checksum = compute_save_diary_checksum(save);
    return save;
}

bool restore_save_diary(SimWorld& world, SaveDiary save, FieldArea& out_area, PartyRoster& out_roster,
                        Inventory& out_inv, SkillInkBank& out_notes, DragonGeneBank& out_genes) {
    // Forward-compatible v1 -> v2 schema migration hook
    if (save.schema_version == 1u) {
        save.schema_version = kSemanticSaveSchemaVersion;
        save.checksum = compute_save_diary_checksum(save);
    }
    if (save.schema_version != kSemanticSaveSchemaVersion) return false;
    if (save.checksum != compute_save_diary_checksum(save)) return false;

    Opt<Str> reserve_payload;
    if (const auto it = save.slice.mod_saves.find(Str{kReservePartyModSaveKey}); it != save.slice.mod_saves.end()) {
        reserve_payload = it->second;
    }

    Party flat_party{};
    if (save.slice.ecs_snapshot_json.empty()) {
        world.registry().clear();
        world.mod_saves().clear();
        for (const auto& [key, data] : save.slice.mod_saves) {
            if (key == kReservePartyModSaveKey) continue;
            world.mod_saves().set(key, std::as_bytes(std::span{data}));
        }
        restore_party_state(world, save.slice, out_area, flat_party, out_inv);
    } else if (!load_slice_state(world, save.slice, out_area, flat_party, out_inv)) {
        return false;
    } else {
        world.mod_saves().blobs.erase(Str{kReservePartyModSaveKey});
    }

    out_roster.active = std::move(flat_party.members);
    out_roster.reserve.clear();
    if (reserve_payload && !deserialize_reserve_party(world, *reserve_payload, out_roster.reserve)) {
        return false;
    }
    out_roster.formation = save.formation;

    out_notes.stored_skills.clear();
    for (const u64 sid : save.skill_notes) out_notes.stored_skills.insert(sid);

    out_genes.unlocked_genes = std::move(save.dragon_genes);

    for (usize i = 0; i < out_roster.active.size() && i < save.apprenticeships.size(); ++i) {
        if (save.apprenticeships[i].master_id.empty()) continue;
        world.registry().emplace_or_replace<Apprenticeship>(out_roster.active[i], std::move(save.apprenticeships[i]));
        world.relations().set_exclusive(out_roster.active[i], kRelApprenticeOf, world.registry().create());
    }
    return true;
}

} // namespace bof3
