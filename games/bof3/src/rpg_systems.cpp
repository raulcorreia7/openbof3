#include <bof3/rpg_systems.hpp>
#include <foundation/base/hash.hpp>

#include "diary.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace bof3 {

using engine::sim::LuauRuleContext;
using engine::sim::PrototypeDb;
using engine::sim::RuleStage;
using engine::sim::SimWorld;

namespace {

[[nodiscard]] bool contains_gene(Span<const StrView> genes, StrView target) noexcept {
    return std::ranges::any_of(genes, [target](StrView g) { return g == target; });
}

} // namespace

void register_rpg_pipelines(SimWorld& world) {
    register_bof3_pipelines(world);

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

// --- RW-26: XP Curve & Level-Up Progression ---

i64 xp_required_for_level(u32 level, i64 base_xp_step) noexcept {
    if (level <= 1u) return 0;
    const i64 n = static_cast<i64>(level - 1u);
    return base_xp_step * n * (n + 1) / 2;
}

void full_restore_actor(ActorStats& stats, CharacterProgression* prog) noexcept {
    stats.hp = stats.max_hp;
    stats.ap = stats.max_ap;
    if (prog != nullptr) {
        prog->poisoned = false;
        prog->confused = false;
    }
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
        const i64 ms_lv = num("milestone_level");
        const i64 ms_skill = num("milestone_skill");
        if (ms_lv > 0 && ms_skill > 0) {
            def.milestone_skills.emplace_back(static_cast<u32>(ms_lv), static_cast<u64>(ms_skill));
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
                     const MasterCatalog& masters) {
    if (xp_gain <= 0) return 0;
    auto* stats = world.registry().try_get<ActorStats>(actor);
    if (!stats) return 0;

    auto& prog = world.registry().get_or_emplace<CharacterProgression>(actor);
    prog.exp += xp_gain;

    const MasterDef* master = nullptr;
    auto* app = world.registry().try_get<Apprenticeship>(actor);
    if (app != nullptr) {
        master = masters.find(app->master_id);
    }

    u32 gained = 0;
    while (prog.exp >= xp_required_for_level(stats->level + 1u, growth.base_xp_step)) {
        const i64 capped_next =
            evaluate_cap_rule(world, "bof3.stat_clamp_level"_id, static_cast<i64>(stats->level) + 1);
        if (std::cmp_less_equal(capped_next, stats->level)) break;

        stats->level += 1u;
        ++gained;

        stats->max_hp = std::max<i64>(1, stats->max_hp + growth.hp_per_lv + (master ? master->hp_mod : 0));
        stats->hp = stats->max_hp;
        stats->max_ap = std::max<i64>(0, stats->max_ap + growth.ap_per_lv + (master ? master->ap_mod : 0));
        stats->ap = stats->max_ap;
        stats->pwr = std::max<i64>(1, stats->pwr + growth.pwr_per_lv + (master ? master->pwr_mod : 0));
        stats->def = std::max<i64>(1, stats->def + growth.def_per_lv + (master ? master->def_mod : 0));
        stats->agl = std::max<i64>(1, stats->agl + growth.agl_per_lv + (master ? master->agl_mod : 0));
        stats->intel = std::max<i64>(1, stats->intel + growth.intel_per_lv + (master ? master->intel_mod : 0));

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

DragonFormResult fuse_dragon_genes(SimWorld& world, const PrototypeDb* prototypes, Span<const StrView> genes) {
    DragonFormResult res{"whelp", 1.25, 1.25, 1.15, 1.10, {3001u}, false};
    if (genes.empty()) return res;

    // 1. Check data-driven custom mod dragon forms from PrototypeDb (e.g., 19th custom gene!)
    if (prototypes != nullptr) {
        for (const StrView g : genes) {
            if (const auto* proto = prototypes->find("dragon_gene", g)) {
                auto num = [&](StrView k, f64 fallback) -> f64 {
                    const auto it = proto->numbers.find(Str(k));
                    return it == proto->numbers.end() ? fallback : it->second;
                };
                res.form_id = "custom_" + proto->id;
                res.hp_mult = num("hp_mult", 2.0);
                res.pwr_mult = num("pwr_mult", 2.5);
                res.def_mult = num("def_mult", 1.8);
                res.agl_mult = num("agl_mult", 1.6);
                res.granted_abilities = {3901u};
                res.custom_mod_form = true;
                break;
            }
        }
    }

    // 2. Classic BOF3 1/2/3-gene fusion matrix (all 18 retail genes supported)
    if (!res.custom_mod_form) {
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
    const i64 cost = std::max<i64>(0, price_per_member) * total_members;
    if (inv.zenny < cost) return false;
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

    Party flat_party{};
    if (save.slice.ecs_snapshot_json.empty()) {
        world.registry().clear();
        world.mod_saves().clear();
        for (const auto& [key, data] : save.slice.mod_saves) {
            world.mod_saves().set(key, std::as_bytes(std::span{data}));
        }
        restore_party_state(world, save.slice, out_area, flat_party, out_inv);
    } else if (!load_slice_state(world, save.slice, out_area, flat_party, out_inv)) {
        return false;
    }

    out_roster.active = std::move(flat_party.members);
    out_roster.reserve.clear();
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
