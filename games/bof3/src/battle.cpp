#include "battle.hpp"

#include <bof3/compat/dragon.hpp>
#include <bof3/compat/progression.hpp>

#include "draw.hpp"
#include "party_catalog.hpp"
#include "session.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3 {
namespace {

using engine::sim::RenderFrameOutput;
using std::to_string;

constexpr auto actions =
    std::to_array<StrView>({"Attack", "Ability", "Examine", "Pilfer", "Dragon Genes", "Herb", "Defend", "Escape"});
constexpr StrId venom = "bmagic011"_id;

[[nodiscard]] i32 stat(f64 value) {
    if (!std::isfinite(value)) return 0;
    return static_cast<i32>(std::clamp(value, 0.0, static_cast<f64>(std::numeric_limits<i32>::max())));
}

i64 scaled_hp(i64 hp, f64 factor) {
    if (hp <= 0 || !std::isfinite(factor)) return hp;
    const auto value = static_cast<f64>(hp) * factor;
    if (value >= static_cast<f64>(std::numeric_limits<i64>::max())) return std::numeric_limits<i64>::max();
    return static_cast<i64>(std::max(1.0, std::round(value)));
}

void apply_resistances(const Session& game, StrView category, StrView id, std::array<u8, 9>& ranks) {
    const auto* def = game.prototypes ? game.prototypes->find(category, id) : nullptr;
    if (!def) return;
    for (usize i = 0; i < ranks.size(); ++i) {
        const auto rank = def->numbers.find("resistance_" + to_string(i));
        if (rank != def->numbers.end() && rank->second >= 0 && rank->second <= 7)
            ranks[i] = static_cast<u8>(rank->second);
    }
}

BattleUnit party_unit(Session& game, usize index) {
    const auto member = game.roster.active[index];
    const auto stats = compute_effective_stats(game.world, member, game.items, game.roster.formation, index);
    const auto& registry = game.world.registry();
    const auto* name = registry.try_get<MemberName>(member);
    BattleUnit unit;
    unit.name = name ? name->name : "Ally " + to_string(index + 1);
    if (name) unit.alias = name->alias;
    unit.id = static_cast<u32>(index + 1);
    unit.hp = stats.hp;
    unit.max_hp = stats.max_hp;
    unit.ap = stats.ap;
    unit.max_ap = stats.max_ap;
    unit.pwr = stat(static_cast<f64>(stats.pwr));
    unit.def = stat(static_cast<f64>(stats.def));
    unit.agl = stat(static_cast<f64>(stats.agl));
    unit.intl = stat(static_cast<f64>(stats.intel));
    unit.level = stats.level;
    unit.form_id = unit.name == "Whelp" ? "whelp"_id : StrId{};
    for (u64 skill : available_abilities(game, member)) unit.known_skills.emplace_back(skill);
    return unit;
}

// battle/03/battle_form_change.c keeps a pre-fusion template. The human
// body's HP survives independently of the dragon's HP. AP and ailments carry over.
struct DragonTemplate {
    BattleUnit human;
    std::array<u8, 9> resistances;
    i64 upkeep;
};

bool restore_form(Session& game, BattleUnit& unit, std::array<u8, 9>& ranks, Str& splice) {
    auto& registry = game.world.registry();
    const auto member = game.roster.active[unit.id - 1];
    auto* saved = registry.try_get<DragonTemplate>(member);
    if (!saved) return false;
    saved->human.ap = unit.ap;
    saved->human.statuses = std::move(unit.statuses);
    saved->human.defending = false;
    unit = std::move(saved->human);
    ranks = saved->resistances;
    splice.clear();
    registry.remove<DragonTemplate>(member);
    return true;
}

// Successful random bytes out of 256. BATTLE's item table and Pilfer/Steal
// use distinct curves even when the enemy has the same rarity for both.
u32 drop_chance(const Loot& loot) {
    constexpr auto chances = std::to_array<u32>({0, 1, 2, 4, 8, 32, 128, 256});
    return loot.rate < chances.size() ? chances[loot.rate] : 0;
}

u32 theft_chance(const Loot& loot, const BattleUnit& actor, const BattleUnit& enemy) {
    constexpr auto chances = std::to_array<u32>({0, 1, 3, 6, 12, 16, 32, 32});
    constexpr auto thresholds = std::to_array<i32>({-50, -30, -20, -10, 9, 19, 29, 49});
    const i64 difference = static_cast<i64>(actor.agl) - enemy.agl;
    const auto bonus = std::ranges::upper_bound(thresholds, difference) - thresholds.begin();
    return loot.rate < chances.size() ? chances[loot.rate] * (4u + static_cast<u32>(bonus)) : 0;
}

u32 learn_denominator(const Ability& skill, const BattleUnit& actor) {
    constexpr auto normal = std::to_array<u32>({1, 2, 4, 8, 12, 16, 24, 48});
    constexpr auto peco = std::to_array<u32>({1, 2, 3, 6, 8, 12, 18, 36});
    const auto rank = skill.type >> 4u;
    if (rank >= normal.size()) return 0;
    return actor.name == "Peco" ? peco[rank] : normal[rank];
}

bool mine_worker(const Enemy* foe) {
    return foe && foe->hp == 65535 && foe->special_id >= 3 && foe->special_id <= 7;
}

Str gene_text(const Session& game, StrView id, StrView key) {
    const auto* def = game.prototypes ? game.prototypes->find("dragon_gene", id) : nullptr;
    if (!def) return {};
    const auto it = def->strings.find(Str{key});
    return it == def->strings.end() ? Str{} : it->second;
}

Str loot_name(const ItemCatalog& items, u64 id) {
    if (const auto* item = items.find(id)) return item->id;
    return "Item " + to_string(id);
}

f32 position_x(bool party, f32 t) {
    return party ? .57f + t * .39f : .43f - t * .39f;
}

usize cycle(usize index, usize count, bool previous) {
    if (previous) return index == 0 ? count - 1 : index - 1;
    return index + 1 == count ? 0 : index + 1;
}

} // namespace

void Combat::use_training_catalog() {
    if (!training_spells_.spells.empty()) return;
    bosses.register_all_35_bof3_bosses();
    training_spells_.register_all_124_bmagic_effects();
}

void Combat::configure(const GameContent& host) {
    campaign_ = &host.campaign;
    enemy_art_ = host.enemies;
    menu_art_ = host.art;
    party_animations_ = host.party_animations;
    enemy_animations_ = host.enemy_animations;
    abilities_ = host.abilities;
    training_ = host.areas.empty() && abilities_.empty();
    boss_index = 0;
    bosses.bosses.clear();
    boss_records_.clear();
    training_spells_.spells.clear();
    if (training_) {
        use_training_catalog();
        return;
    }
    ankerl::unordered_dense::set<u32> seen;
    for (const auto& area : host.areas) {
        for (const auto& unit : area.units) {
            if (!unit.boss || unit.hp <= 0 || !seen.insert(unit.id).second) continue;
            bosses.register_custom_boss({to_string(unit.id), unit.name, unit.hp, unit.pwr, unit.def, unit.agl, {}});
            auto& formation = boss_records_.emplace_back();
            for (const auto& group : area.scripted_formations) {
                if (!std::ranges::any_of(
                        group, [&](u32 slot) { return slot < area.units.size() && &area.units[slot] == &unit; }))
                    continue;
                for (u32 slot : group) {
                    if (slot < area.units.size()) formation.push_back(&area.units[slot]);
                }
                break;
            }
            if (formation.empty()) formation.push_back(&unit);
        }
    }
}

const Ability* Combat::ability(StrId id) const {
    // Older diaries used the two training spell names.
    if (id == "bmagic001"_id) id = StrId{91};
    if (id == venom) id = StrId{130};
    if (id.hash < abilities_.size() && abilities_[id.hash].id == id.hash) return &abilities_[id.hash];
    const auto it = std::ranges::find(abilities_, id.hash, &Ability::id);
    return it != abilities_.end() ? &*it : nullptr;
}

void Combat::add_opponent(const Enemy& foe) {
    if (foe.hp <= 0) return;
    auto& enemy = battle_.combatants.emplace_back();
    enemy.id = static_cast<u32>(battle_.combatants.size());
    enemy.name = foe.name;
    enemy.is_party = false;
    enemy.hp = enemy.max_hp = foe.hp;
    enemy.ap = enemy.max_ap = foe.ap;
    enemy.level = foe.level;
    enemy.intl = stat(foe.intellect);
    enemy.pwr = foe.pwr;
    enemy.def = foe.def;
    enemy.agl = foe.agl;
    enemy.exp_yield = foe.xp;
    enemy.zenny_yield = foe.money;
    if (training_) {
        enemy.examinable_skills.push_back(venom);
        enemy.drop_item_id = StrId{kHerb};
        opponents_.push_back({});
        return;
    }
    auto& state = opponents_.emplace_back();
    state.record = &foe;
    if (!boss_music_) boss_music_ = foe.special_id;
    state.tactics = &foe.tactics;
    state.flags = foe.action_flags;
    state.triggered.resize(foe.reactions.size());
    state.resistances = foe.resistances;
    for (u32 id : foe.skills) {
        const auto* skill = ability(StrId{id});
        if (!skill || skill->name.empty() || skill->name == "Noting") continue;
        enemy.known_skills.emplace_back(id);
        if (skill->ability_flags & 2u) enemy.examinable_skills.emplace_back(id);
    }
}

void Combat::add_encounter(const FieldMap& grid, u64 seed) {
    const auto& formations = grid.formations.empty() ? grid.scripted_formations : grid.formations;
    if (formations.empty()) {
        if (training_) {
            for (const auto& foe : grid.units) add_opponent(foe);
        }
        return;
    }
    const auto& group = formations[seed % formations.size()];
    for (u32 slot : group) {
        if (slot < grid.units.size()) add_opponent(grid.units[slot]);
    }
}

void Combat::start(Session& game, u64 seed, bool boss, const Enemy* opponent, const FieldMap* scripted, u32 script_id) {
    if (training_) use_training_catalog();
    phases_.clear();
    turns_.clear();
    opponents_.clear();
    selected_genes_.clear();
    gene_cursor_.reset();
    skill_cursor_.reset();
    stolen_ = learned_ = 0;
    impacts_ = boss_music_ = signal_ = reactions_ = 0;
    available_genes_ = game.genes.unlocked_genes;
    gene_costs_.clear();
    gene_titles_.clear();
    gene_descriptions_.clear();
    for (const auto& id : available_genes_) {
        auto title = gene_text(game, id, "name");
        i32 cost = 5;
        const auto* def = game.prototypes ? game.prototypes->find("dragon_gene", id) : nullptr;
        if (def && def->numbers.contains("ap_cost")) cost = stat(def->numbers.at("ap_cost"));
        gene_costs_.push_back(cost);
        gene_titles_.push_back((title.empty() ? id : title) + "  " + to_string(cost) + " AP");
        gene_descriptions_.push_back(gene_text(game, id, "description"));
    }
    time_ = 0;
    fx_ = {};
    party_size_ = game.roster.active.size();
    party_resistances_.resize(party_size_);
    party_splices_.assign(party_size_, {});
    party_ap_rings_.assign(party_size_, {false, false});
    std::vector<BattleUnit> units;
    units.reserve(party_size_ + (boss || !game.grid ? 1 : game.grid->units.size()));
    for (usize i = 0; i < party_size_; ++i) {
        game.world.registry().remove<DragonTemplate>(game.roster.active[i]);
        if (const auto* st = game.world.registry().try_get<ActorStats>(game.roster.active[i])) {
            const bool spirit = std::ranges::contains(st->equipment, item_id(3, compat::kAccessorySpiritRing),
                                                      &EquipmentSlot::item_proto_id);
            const bool shaman = std::ranges::contains(st->equipment, item_id(3, compat::kAccessoryShamansRing),
                                                      &EquipmentSlot::item_proto_id);
            party_ap_rings_[i] = {spirit, shaman};
        }
        auto unit = party_unit(game, i);
        auto id = unit.name;
        for (auto& ch : id) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        party_resistances_[i].fill(2);
        party_resistances_[i][5] = 5;
        apply_resistances(game, unit.form_id ? "dragon_form" : "character", id, party_resistances_[i]);
        if (!abilities_.empty()) std::erase_if(unit.known_skills, [this](StrId skill) { return !ability(skill); });
        units.push_back(std::move(unit));
    }
    battle_.start(seed, std::move(units));
    battle_.scripted = (scripted != nullptr) || boss;
    battle_.guaranteed_escape = training_ || game.area.area_id == "dev_gym";
    log_ = "Choose a command";
    if (scripted) {
        usize index = 0;
        if (script_id) {
            boss_music_ = script_id;
            index = scripted->scripted_formations.size();
            if (campaign_ && script_id < campaign_->encounters.size()) {
                const auto slot = campaign_->encounters[script_id].slot;
                const auto it = std::ranges::find(scripted->scripted_slots, slot);
                if (it != scripted->scripted_slots.end())
                    index = static_cast<usize>(it - scripted->scripted_slots.begin());
            }
        }
        if (index < scripted->scripted_formations.size()) {
            const auto& group = scripted->scripted_formations[index];
            for (u32 slot : group) {
                if (slot < scripted->units.size()) add_opponent(scripted->units[slot]);
            }
        }
    } else if (opponent) {
        add_opponent(*opponent);
    } else if (boss && boss_index < boss_records_.size()) {
        for (const auto* foe : boss_records_[boss_index]) add_opponent(*foe);
    } else if (boss && training_ && boss_index < bosses.bosses.size()) {
        const auto& def = bosses.bosses[boss_index];
        add_opponent({def.name, 0, stat(static_cast<f64>(def.max_hp)), def.pwr, def.def, def.agl,
                      stat(static_cast<f64>(def.max_hp)), stat(static_cast<f64>(def.max_hp) / 2), 1, 20, 10});
        phases_ = def.phases;
    } else if (!boss && game.grid && game.grid->area_id == game.area.area_id) {
        add_encounter(*game.grid, seed);
    }

    if (opponents_.empty() && training_) {
        add_opponent({"Training Goo", 0, 90, 14, 8, 8, 60, 30});
        log_ = "Practice encounter";
    }
    attack_start_.assign(battle_.combatants.size(), -1);
    target_ = party_size_;
    turn_ = 0;
    action_ = Action::Attack;
    if (opponents_.empty()) {
        battle_.active = false;
        rewards_ = {};
        log_ = "No encounter data here";
        return;
    }
    if (mine_worker(opponents_.front().record)) log_ = "Select Ability, then Whelp Breath";
    advance(game);
}

void Combat::select_target(bool previous) {
    const usize count = battle_.combatants.size() - party_size_;
    do {
        target_ = party_size_ + cycle(target_ - party_size_, count, previous);
    } while (!battle_.combatants[target_].alive());
}

// Consume automatic turns until the next living party member or the end of combat.
void Combat::advance(Session& game) {
    while (true) {
        rewards_ = battle_.evaluate_outcome();
        if (!battle_.active) {
            settle(game);
            return;
        }
        if (turn_ == turns_.size()) {
            for (auto& unit : battle_.combatants) {
                unit.statuses.tick_turn_end(unit.hp, unit.max_hp);
                if (!unit.is_party || !unit.form_id) continue;
                // Battle_StepBattlers in battle/03/battle_round_end.c.
                const auto member = game.roster.active[unit.id - 1];
                const auto* form = game.world.registry().try_get<DragonTemplate>(member);
                if (!form) continue;
                if (unit.ap < form->upkeep)
                    restore_form(game, unit, party_resistances_[unit.id - 1], party_splices_[unit.id - 1]);
                else
                    unit.ap -= form->upkeep;
            }
            turns_ = battle_.compute_turn_order();
            ++battle_.round_number;
            turn_ = 0;
        }
        BattleUnit& unit = battle_.combatants[turns_[turn_].combatant_id - 1];
        if (unit.statuses.has("status.sleep"_id) || unit.statuses.has("status.paralyzed"_id) ||
            unit.statuses.has("status.petrified"_id)) {
            ++turn_;
            continue;
        }
        if (unit.alive() && unit.is_party) {
            if (!battle_.combatants[target_].alive()) select_target(false);
            return;
        }
        if (unit.alive()) enemy_turn(game, unit);
        ++turn_;
    }
}

void Combat::settle(Session& game) {
    u32 gained = 0;
    for (usize i = 0; i < party_size_; ++i) {
        auto& unit = battle_.combatants[i];
        if (unit.form_id) restore_form(game, unit, party_resistances_[i], party_splices_[i]);
        const auto member = game.roster.active[i];
        auto& stats = game.world.registry().get<ActorStats>(member);
        stats.hp = std::min(stats.max_hp, unit.hp);
        if (unit.form_id && unit.max_hp > 0 && unit.max_hp != stats.max_hp)
            stats.hp = scaled_hp(unit.hp, static_cast<f64>(stats.max_hp) / static_cast<f64>(unit.max_hp));
        stats.ap = unit.ap;
        if (rewards_.victory && unit.alive())
            gained += grant_experience(game.world, member, rewards_.total_exp, {}, game.masters, game.prototypes);
    }
    if (!rewards_.victory) {
        log_ = rewards_.game_over ? "Defeat" : "Escaped";
        return;
    }
    game.inventory.zenny += rewards_.total_zenny;
    for (const auto& foe : opponents_) {
        if (!foe.record || foe.fled) continue;
        const auto& loot = foe.record->drop;
        if (loot.id && loot.rate && (battle_.rng.drops().next_u32() & 255u) < drop_chance(loot))
            rewards_.dropped_items.emplace_back(item_id(loot.category, loot.id));
    }
    for (const auto item : rewards_.dropped_items) ++game.inventory.items[item.hash];
    apply_caps_to_inventory(game.world, game.inventory);
    if (std::ranges::all_of(opponents_, &Opponent::fled)) return;
    log_ = "Victory   +" + to_string(rewards_.total_exp) + " EXP   +" + to_string(rewards_.total_zenny) + " Zenny";
    for (const auto item : rewards_.dropped_items) log_ += "   " + loot_name(game.items, item.hash);
    if (gained) log_ += "   Level up!";
}

void Combat::hit(Session& game, BattleCommand cmd) {
    auto& target = battle_.combatants[cmd.target_id - 1];
    if (!target.is_party && mine_worker(opponents_[target.id - 1 - party_size_].record)) {
        log_ = "Select Ability, then Whelp Breath";
        return;
    }
    attack_start_[cmd.actor_id - 1] = time_;
    const i64 before = target.hp;
    const auto result = battle_.execute_command(cmd, &training_spells_);
    if (!result.hit) {
        if (!target.is_party) log_ = target.name + " evaded";
        return;
    }
    auto damage = result.damage;
    if (damage > 0) {
        if (target.is_party && game.roster.formation == FormationKind::Defense) damage -= damage >> 2;
        damage = std::max<i64>(0, evaluate_cap_rule(game.world, "bof3.luau_damage_mod"_id, damage));
        target.hp = std::max<i64>(0, before - damage);
    }
    const usize offset = target.is_party ? 0 : party_size_;
    const usize count = target.is_party ? party_size_ : battle_.combatants.size() - party_size_;
    const f32 t = (static_cast<f32>(target.id - 1 - offset) + .5f) / static_cast<f32>(count);
    const f32 x = position_x(target.is_party, t);
    // Automatic turns can hit the same unit several times in one frame.
    std::erase_if(fx_.popups, [x](const auto& popup) { return popup.world_pos.x == x; });
    ++impacts_;
    fx_.emit_damage({x, 0, 0}, damage, result.critical);
    if (result.critical) fx_.trigger_flash(1.0f, .8f, .3f, .35f);
    if (target.is_party) {
        if (!target.alive() && target.form_id)
            restore_form(game, target, party_resistances_[target.id - 1], party_splices_[target.id - 1]);
        return;
    }
    const auto* foe = opponents_[target.id - 1 - party_size_].record;
    // The first Nue encounter ends on the hit that leaves a quarter of its HP.
    // The second encounter has a distinct script and can be won normally.
    if (foe && foe->special_id == 2 && target.hp <= target.max_hp / 4) {
        withdraw(target);
        return;
    }
    if (cmd.kind == BattleCommandKind::Attack && !cmd.ability_or_item_id) react(target, 0, true, true);
    log_ = target.name + "   " + to_string(-damage) + " HP";
    if (result.critical) log_ += "   Critical!";
}

namespace {

// battle/15/battle_damage_rules.c: elemental damage adds every selected
// element. Healing and status rolls use separate tables on the same row.
std::array<u8, 9> normalized_ranks(Span<const u8> ranks) {
    std::array<u8, 9> out{2, 2, 2, 2, 2, 5, 2, 2, 2};
    for (usize i = 0; i < std::min<usize>(ranks.size(), out.size()); ++i) {
        if (ranks[i] < 8u) out[i] = ranks[i];
    }
    return out;
}

f64 resistance(Span<const u8> ranks, u32 elements, bool physical) {
    constexpr auto holy = std::to_array<f64>({3, 2, 2, 1.5, 1.25, 1, .5, 0});
    const auto norm = normalized_ranks(ranks);
    f64 factor =
        (elements & 31u) ? static_cast<f64>(compat::sum_element_damage(norm, static_cast<u16>(elements))) / 100.0 : 1.0;
    if (physical && (elements & 32u)) factor *= holy[norm[5]];
    return factor;
}

bool status_hit(BattleSession& battle, const BattleUnit& actor, const BattleUnit& target, Span<const u8> ranks,
                const Ability& skill) {
    const auto mask = static_cast<u16>(skill.elements | ((skill.ability_flags & 1u) << 8u));
    const auto rate = compat::element_status_hit_rate(normalized_ranks(ranks), mask);
    if (rate < 0) return true;
    const auto threshold = std::min(100, 50 + actor.intl / 5) * rate * std::max(50, 125 - target.intl / 5) / 10000;
    return std::cmp_less(battle.rng.battle().next_u32() % 100u, threshold);
}

bool support_spell(const BattleUnit& actor, BattleUnit& target, const Ability& spell, Span<const u8> ranks) {
    const auto name = StrView{spell.name};
    if (spell.id == 32 || spell.id == 33 || (spell.id >= 70 && spell.id <= 74) ||
        (spell.id >= 174 && spell.id <= 178)) {
        const auto norm = normalized_ranks(ranks);
        const auto power = static_cast<u8>(std::clamp<u32>(spell.power, 0u, std::numeric_limits<u8>::max()));
        const auto intl = static_cast<u16>(std::clamp<i32>(actor.intl, 0, std::numeric_limits<u16>::max()));
        const i64 amount = -static_cast<i64>(compat::calc_heal(power, intl, norm[5]));
        target.hp += std::clamp(amount, -target.hp, target.max_hp - target.hp);
    } else if (name == "Cure" || name == "Rest" || name == "Snooze") {
        target.hp += std::min<i64>(target.max_hp - target.hp, spell.power);
        if (name == "Rest" || name == "Snooze") target.ap += std::min<i64>(target.max_ap - target.ap, 1);
    } else if (name == "Raise Dead" || name == "Resurrect" || name == "Benediction") {
        target.hp = name == "Raise Dead" ? 1 : target.max_hp;
        target.statuses.active.clear();
    } else if (name == "Purify" || name == "Remedy") {
        target.statuses.active.clear();
    } else if (name == "Protect" || name == "Shield") {
        target.def = stat(target.def * (1.0 + spell.power / 100.0));
    } else if (name == "Speed" || name == "Celerity") {
        target.agl = stat(target.agl * (1.0 + spell.power / 100.0));
    } else if (name == "Might" || name == "War Shout" || name == "Focus" || name == "Steroids") {
        target.pwr = stat(target.pwr * (1.0 + spell.power / 100.0));
    } else if (name == "Enlighten" || name == "Meditation") {
        target.intl = stat(target.intl * (1.0 + spell.power / 100.0));
    } else if (name == "Last Resort") {
        target.pwr = stat(target.pwr + static_cast<f64>(target.def));
        target.def = 0;
    } else if (name == "Barrier" || name == "Resist") {
        target.statuses.apply("status.barrier"_id, 3);
    } else if (name == "Transfer") {
        target.ap += std::min<i64>(target.max_ap - target.ap, spell.power);
    } else {
        return false;
    }
    return true;
}

bool impair(BattleUnit& unit, const Ability& skill) {
    const auto name = StrView{skill.name};
    if (name == "Sleep" || name == "Dream Breath" || name == "Hypnotize") {
        unit.statuses.apply("status.sleep"_id, 3);
    } else if (name == "Confuse") {
        unit.statuses.apply("status.confused"_id, 3);
    } else if (name == "Blind" || name == "Pollen") {
        unit.statuses.apply("status.blind"_id, 3);
    } else if (name == "Silence") {
        unit.statuses.apply("status.silence"_id, 3);
    } else if (name == "Venom" || name == "Chlorine" || name == "Venom Breath") {
        unit.statuses.apply("status.poison"_id, 3);
    } else {
        auto* affected = &unit.def;
        if (name == "Slow" || name == "Molasses" || name == "Chill")
            affected = &unit.agl;
        else if (name == "Blunt")
            affected = &unit.pwr;
        else if (name == "Mind Flay")
            affected = &unit.intl;
        else if (name != "Weaken" && name != "Snap")
            return false;
        *affected = stat(*affected * (1.0 + (static_cast<f64>(skill.power) - 256) / 100));
    }
    return (skill.ability_flags & 8u) == 0;
}

u32 strikes(BattleSession& battle, StrView name) {
    if (name == "Double Blow") return 2;
    if (name == "Triple Blow") return 3;
    if (name == "Multistrike") return static_cast<u32>(battle.rng.battle().range(1, 4));
    return 1;
}

} // namespace

bool Combat::cast(Session& game, BattleCommand cmd, const Ability& skill) {
    auto& actor = battle_.combatants[cmd.actor_id - 1];
    u32 ap_cost = skill.cost;
    if (actor.is_party && actor.id >= 1u && actor.id - 1u < party_ap_rings_.size()) {
        const auto [spirit, shaman] = party_ap_rings_[actor.id - 1u];
        ap_cost = compat::ability_ap_cost(skill.cost, spirit, shaman);
    }
    if (std::cmp_less(actor.ap, ap_cost) || ((skill.ability_flags & 4u) && actor.statuses.has("status.silence"_id))) {
        if (actor.is_party) log_ = actor.statuses.has("status.silence"_id) ? "Silenced" : "Not enough AP";
        return false;
    }
    if (skill.id == 217 && actor.is_party) {
        if (!restore_form(game, actor, party_resistances_[actor.id - 1], party_splices_[actor.id - 1])) {
            log_ = "Already in human form";
            return false;
        }
        actor.ap -= ap_cost;
        log_ = actor.display() + " used " + skill.name;
        return true;
    }
    if (skill.name == "Watch Enemy" || skill.name == "Unmotivate" || skill.name == "Bad back" ||
        skill.name == "Noting") {
        actor.defending = false;
        log_ = actor.display() + " waits";
        return true;
    }
    if (actor.is_party && (skill.name == "Steal" || skill.name == "Pilfer")) return pilfer(game, actor);

    const bool multiple = (skill.flags & 0x10u) != 0;
    const bool both = multiple && (skill.flags & 0x80u) && !(skill.flags & 0x40u);
    const bool aid = !(skill.flags & 0x20u);
    const bool revive = skill.name == "Raise Dead" || skill.name == "Resurrect" || skill.name == "Benediction";
    const auto& units = battle_.combatants;
    auto target = aid ? actor.id : cmd.target_id;
    if (aid && (skill.flags & 0x40u)) {
        for (const auto& unit : units) {
            if (unit.is_party != actor.is_party || unit.alive() == revive) continue;
            if (!unit.is_party && opponents_[unit.id - 1 - party_size_].fled) continue;
            const auto& chosen = units[target - 1];
            if (revive || unit.max_hp - unit.hp > chosen.max_hp - chosen.hp) target = unit.id;
        }
    }
    bool used = false;
    for (auto& unit : battle_.combatants) {
        if (unit.alive() == revive || (!both && (unit.is_party == actor.is_party) != aid) ||
            (!multiple && unit.id != target))
            continue;
        const auto* foe = unit.is_party ? nullptr : opponents_[unit.id - 1 - party_size_].record;
        Span<const u8> ranks;
        if (unit.is_party) ranks = party_resistances_[unit.id - 1];
        if (foe) ranks = opponents_[unit.id - 1 - party_size_].resistances;
        if (aid) {
            if (!unit.is_party && opponents_[unit.id - 1 - party_size_].fled) continue;
            if (support_spell(actor, unit, skill, ranks)) used = true;
            continue;
        }
        if (mine_worker(foe)) {
            // The mine script lowers both HP fields immediately before Whelp Breath connects.
            if (skill.id == 120 && actor.id == 1) {
                ++impacts_;
                unit.hp = 0;
                unit.max_hp = 1;
                used = true;
            }
            continue;
        }
        const bool physical = (skill.ability_flags & 8u) != 0;
        cmd.ability_or_item_id = StrId{skill.id};
        const auto multiplier = resistance(ranks, skill.elements, physical);
        used = true;
        if (!multiplier || (!physical && unit.statuses.has("status.barrier"_id))) continue;
        const bool passed = status_hit(battle_, actor, unit, ranks, skill);
        if (!passed && !physical) continue;
        if (passed && impair(unit, skill)) {
            if (foe) react(unit, skill.elements, true);
            continue;
        }
        cmd.kind = physical ? BattleCommandKind::Attack : BattleCommandKind::Ability;
        cmd.power_bonus = skill.power < 128 ? stat(skill.power) : 0;
        cmd.target_id = unit.id;
        battle_.damage_multiplier = multiplier;
        const u32 count = strikes(battle_, skill.name);
        for (u32 i = 0; i < count && unit.alive(); ++i) hit(game, cmd);
        battle_.damage_multiplier = 1.0;
        if (foe) react(unit, skill.elements, true, physical);
    }
    if (!used) {
        if (actor.is_party) log_ = skill.name + " is unavailable";
        return false;
    }
    attack_start_[actor.id - 1] = time_;
    actor.ap -= ap_cost;
    actor.defending = false;
    if (actor.is_party) log_ = actor.display() + " used " + skill.name;
    return true;
}

bool Combat::pilfer(Session& game, BattleUnit& actor) {
    auto& foe = opponents_[target_ - party_size_];
    auto& enemy = battle_.combatants[target_];
    const Loot loot = foe.record ? foe.record->steal : Loot{3, 0, 7};
    if (foe.robbed || !loot.id || !loot.rate) {
        log_ = "Nothing left to steal";
        return false;
    }
    actor.defending = false;
    if ((battle_.rng.drops().next_u32() & 255u) >= theft_chance(loot, actor, enemy)) {
        log_ = actor.display() + " failed to steal";
        return true;
    }
    const auto id = item_id(loot.category, loot.id);
    ++game.inventory.items[id];
    apply_caps_to_inventory(game.world, game.inventory);
    foe.robbed = true;
    ++stolen_;
    if (!foe.record) enemy.drop_item_id = {};
    log_ = actor.display() + " stole " + loot_name(game.items, id);
    return true;
}

namespace {

// The turn evaluator and the incoming-hit evaluator in BATTLE update the same
// decision row. A turn condition only fires on entry, then rearms when false.
bool turn_trigger(u32 condition, const BattleUnit& unit, const BattleSession& battle, u32 signal) {
    const auto living = [&](bool party) {
        return std::ranges::count_if(battle.combatants,
                                     [&](const auto& other) { return other.is_party == party && other.alive(); });
    };
    const auto round = battle.round_number;
    switch (condition) {
    case 11:
        return unit.hp <= unit.max_hp / 4;
    case 12:
        return unit.hp <= unit.max_hp / 2;
    case 13:
        return unit.ap <= unit.max_ap / 5;
    case 14:
        return std::ranges::any_of(battle.combatants, [](const auto& other) {
            return !other.is_party && other.alive() && other.hp <= other.max_hp / 4;
        });
    case 15:
        return std::cmp_less(living(false), std::ranges::count(battle.combatants, false, &BattleUnit::is_party));
    case 16:
        return living(false) == 1;
    case 17:
        return unit.hp > unit.max_hp / 2;
    case 18:
        return unit.ap > unit.max_ap / 2;
    case 19:
        return round == 2;
    case 20:
        return round == 10;
    case 21:
        return battle.combatants.front().level >= unit.level + 6;
    case 25:
        return round % 2 == 0;
    case 26:
        return round % 2 != 0;
    case 27:
        return round % 3 == 0;
    case 28:
        return round % 3 != 0;
    case 29:
        return living(true) == 1;
    case 30:
        return living(true) != 1;
    case 31:
        return living(false) == std::ranges::count(battle.combatants, false, &BattleUnit::is_party);
    case 32:
        return living(false) != 1;
    case 39:
        return signal == 1;
    default:
        return false;
    }
}

bool hit_trigger(u32 condition, const BattleUnit& unit, u32 elements, bool physical, bool nothing_to_steal) {
    if (condition <= 8) {
        constexpr auto bits = std::to_array<u32>({1, 2, 4, 8, 16, 32, 64, 256, 128});
        return (elements & bits[condition]) != 0;
    }
    switch (condition) {
    case 9:
        return !physical;
    case 10:
        return physical;
    case 22:
        return unit.statuses.has("status.blind"_id);
    case 23:
        return unit.statuses.has("status.poison"_id);
    case 24:
        return nothing_to_steal;
    case 36:
        return physical;
    case 37:
        return !unit.alive();
    case 33:
    case 34:
    case 35:
        return (elements & (1u << (condition - 33))) != 0;
    default:
        return false;
    }
}

} // namespace

void Combat::react(BattleUnit& enemy, u32 elements, bool attacked, bool physical) {
    auto& state = opponents_[enemy.id - 1 - party_size_];
    if (!state.record) return;
    const auto& reactions = state.record->reactions;
    const bool nothing_to_steal = state.robbed || !state.record->steal.rate;
    for (usize i = 0; i < reactions.size(); ++i) {
        const auto& rule = reactions[i];
        const auto code = rule.condition;
        if (!enemy.alive() && code != 37u) continue;
        const bool on_hit = code <= 10 || (code >= 22 && code <= 24) || (code >= 33 && code <= 37);
        if (attacked != on_hit) continue;
        const bool repeatable = code >= 33 && code <= 36;
        const bool matches = on_hit ? hit_trigger(code, enemy, elements, physical, nothing_to_steal)
                                    : turn_trigger(code, enemy, battle_, signal_);
        if (!matches) {
            if (!on_hit) state.triggered[i] = 0;
            continue;
        }
        if (!repeatable && state.triggered[i]) continue;
        if (!repeatable) state.triggered[i] = 1;
        ++reactions_;
        state.tactics = &rule;
        const auto mult = rule.value / 10.0;
        switch (rule.modifier) {
        case 1:
            state.flags = rule.mask;
            break;
        case 3:
            if (rule.mask & 128u) enemy.hp = std::min(enemy.max_hp, scaled_hp(enemy.hp, mult));
            if (rule.mask & 64u) enemy.ap = std::min<i64>(enemy.max_ap, stat(static_cast<f64>(enemy.ap) * mult));
            if (rule.mask & 32u) enemy.pwr = stat(enemy.pwr * mult);
            if (rule.mask & 16u) enemy.def = stat(enemy.def * mult);
            if (rule.mask & 8u) enemy.agl = stat(enemy.agl * mult);
            if (rule.mask & 4u) enemy.intl = stat(enemy.intl * mult);
            if (rule.mask & 2u) enemy.level = static_cast<u32>(stat(enemy.level * mult));
            break;
        case 4:
            for (usize j = 0; j < std::min<usize>(8, state.resistances.size()); ++j)
                if (rule.mask & (128u >> j)) state.resistances[j] = static_cast<u8>(rule.value);
            break;
        case 5:
            if (rule.mask & 2u) enemy.def = stat(rule.value);
            if (rule.mask & 1u) enemy.intl = stat(rule.value);
            break;
        case 6:
            if (rule.mask & 2u) enemy.exp_yield = stat(static_cast<f64>(enemy.exp_yield) * mult);
            if (rule.mask & 1u) enemy.zenny_yield = stat(static_cast<f64>(enemy.zenny_yield) * mult);
            break;
        case 7:
            signal_ = rule.mask;
            break;
        default:
            break;
        }
    }
}

void Combat::withdraw(BattleUnit& enemy) {
    opponents_[enemy.id - 1 - party_size_].fled = true;
    enemy.hp = enemy.exp_yield = enemy.zenny_yield = 0;
    log_ = enemy.name + " fled";
}

void Combat::enemy_turn(Session& game, BattleUnit& enemy) {
    const auto* foe = opponents_[enemy.id - 1 - party_size_].record;
    if (mine_worker(foe) && enemy.pwr == 0) return;
    auto& units = battle_.combatants;
    auto index = static_cast<usize>(battle_.rng.ai().range(0, party_size_ - 1));
    while (!units[index].alive()) index = cycle(index, party_size_, false);
    BattleCommand cmd{BattleCommandKind::Attack, enemy.id, units[index].id, {}, {}, 0};
    if (foe) {
        react(enemy);
        auto& state = opponents_[enemy.id - 1 - party_size_];
        const auto& tactics = *state.tactics;
        const u32 shift = (battle_.rng.ai().next_u32() & 3u) * 2;
        const u32 choice = (tactics.pattern >> shift) & 3u;
        if (choice == 1 && (state.flags & 128u)) {
            cmd.kind = BattleCommandKind::Defend;
            (void)battle_.execute_command(cmd);
            return;
        }
        if (choice == 2 && (state.flags & 64u)) {
            withdraw(enemy);
            return;
        }
        if (choice == 3 && (state.flags & 32u) && !tactics.skills.empty()) {
            const auto move = battle_.rng.ai().range(0, tactics.skills.size() - 1);
            const auto* skill = ability(StrId{tactics.skills[move]});
            if (skill && skill->id && cast(game, cmd, *skill)) return;
        }
    }
    if (!phases_.empty() && battle_.round_number % 2 == 0) {
        for (const auto& phase : phases_) {
            if (static_cast<f64>(enemy.hp) * 100 <= static_cast<f64>(enemy.max_hp) * phase.hp_threshold_pct)
                cmd.ability_or_item_id = phase.signature_spell_id;
        }
        const auto spell = std::ranges::find_if(
            training_spells_.spells, [&](const auto& def) { return StrId{def.id} == cmd.ability_or_item_id; });
        if (spell != training_spells_.spells.end() && enemy.ap >= spell->ap_cost) cmd.kind = BattleCommandKind::Ability;
    }
    hit(game, cmd);
}

namespace {

const SpellEffectDef& ability_for(const SpellEffectGraph& graph, const BattleUnit& actor) {
    return *graph.find(std::ranges::contains(actor.known_skills, venom) ? "bmagic011" : "bmagic001");
}

DragonFormResult transform(Session& game, BattleSession& battle, BattleUnit& actor, const std::vector<Str>& genes,
                           const std::vector<usize>& selection) {
    std::vector<StrView> chosen;
    chosen.reserve(selection.size());
    for (usize index : selection) chosen.emplace_back(genes[index]);
    std::array<StrView, 2> allies{};
    usize living = 0;
    for (const auto& member : battle.combatants) {
        if (!member.is_party || !member.alive() || member.id == actor.id) continue;
        allies[living++] = member.name;
        if (living == allies.size()) break;
    }
    if (living < allies.size()) allies = {};
    auto form = fuse_dragon_genes(game.world, game.prototypes, chosen, allies[0], allies[1], &battle.rng.battle());
    actor.form_id = StrId{form.form_id};
    actor.pwr = stat(actor.pwr * form.pwr_mult);
    actor.def = stat(actor.def * form.def_mult);
    actor.agl = stat(actor.agl * form.agl_mult);
    actor.intl = stat(actor.intl * form.intel_mult);
    actor.max_hp = scaled_hp(actor.max_hp, form.hp_mult);
    actor.hp = actor.max_hp;
    actor.defending = false;
    return form;
}

} // namespace

bool Combat::player_turn(Session& game, BattleUnit& actor) {
    auto& enemy = battle_.combatants[target_];
    BattleCommand cmd{BattleCommandKind::Attack, actor.id, enemy.id, {}, {}, 0};
    switch (action_) {
    case Action::Attack:
        hit(game, cmd);
        return true;
    case Action::Ability: {
        if (!training_) {
            if (actor.known_skills.empty()) {
                log_ = "No abilities learned";
                return false;
            }
            if (!skill_cursor_) {
                skill_cursor_ = 0;
                log_ = "Select an ability";
                return false;
            }
            const auto* skill = ability(actor.known_skills[*skill_cursor_]);
            skill_cursor_.reset();
            return skill && cast(game, cmd, *skill);
        }
        const auto& spell = ability_for(training_spells_, actor);
        if (actor.ap < spell.ap_cost) {
            log_ = "Not enough AP";
            return false;
        }
        cmd.kind = BattleCommandKind::Ability;
        cmd.ability_or_item_id = StrId{spell.id};
        hit(game, cmd);
        return true;
    }
    case Action::Examine: {
        if (!training_) {
            const auto candidate = std::ranges::find_if(
                enemy.examinable_skills, [&](StrId id) { return !std::ranges::contains(actor.known_skills, id); });
            if (candidate == enemy.examinable_skills.end()) {
                log_ = "No new skill";
                return true;
            }
            std::iter_swap(enemy.examinable_skills.begin(), candidate);
            const auto* skill = ability(enemy.examinable_skills.front());
            const u32 odds = skill ? learn_denominator(*skill, actor) : 0;
            if (!odds || battle_.rng.battle().next_u32() % odds) {
                actor.defending = false;
                log_ = actor.display() + " failed to learn";
                return true;
            }
        }
        cmd.kind = BattleCommandKind::Examine;
        const auto result = battle_.execute_command(cmd, &training_spells_, &game.notes);
        const auto member = game.roster.active[actor.id - 1];
        auto& book = game.world.registry().get_or_emplace<AbilityBook>(member);
        if (result.hit && learn_ability(book, result.learned_skill_id.hash)) {
            ++learned_;
            const auto* skill = ability(result.learned_skill_id);
            log_ = actor.display() + " learned " + (skill ? skill->name : Str{"Venom"});
            std::erase(enemy.examinable_skills, result.learned_skill_id);
        } else {
            log_ = "No new skill";
        }
        return true;
    }
    case Action::Pilfer:
        return pilfer(game, actor);
    case Action::Dragon: {
        if (!training_ && game.area.area_id != "dev_gym" && actor.name != "Ryu") {
            log_ = "Only Ryu can use Dragon Genes";
            return false;
        }
        if (actor.form_id || available_genes_.empty()) {
            log_ = "Fusion requires an unlocked gene and human form";
            return false;
        }
        if (!gene_cursor_) {
            gene_cursor_ = 0;
            log_ = "Choose genes, then Fuse";
            return false;
        }
        if (*gene_cursor_ < available_genes_.size()) {
            if (!std::erase(selected_genes_, *gene_cursor_)) {
                if (selected_genes_.size() >= 3u) {
                    log_ = "Select up to 3 genes";
                    return false;
                }
                selected_genes_.push_back(*gene_cursor_);
            }
            return false;
        }
        if (selected_genes_.empty()) {
            log_ = "Select at least one gene";
            return false;
        }
        i64 cost = 0;
        for (auto index : selected_genes_) cost += gene_costs_[index];
        if (actor.ap < cost) {
            log_ = "Need " + to_string(cost) + " AP";
            return false;
        }
        auto& ranks = party_resistances_[actor.id - 1];
        if (!training_) {
            const auto member = game.roster.active[actor.id - 1];
            game.world.registry().emplace_or_replace<DragonTemplate>(member, actor, ranks, (cost + 1) / 2);
        }
        const auto form = transform(game, battle_, actor, available_genes_, selected_genes_);
        party_splices_[actor.id - 1] = !form.splice_id.empty() ? form.splice_id : form.form_id;
        actor.ap -= cost;
        if (form.affinity_ranks)
            ranks = *form.affinity_ranks;
        else if (!form.splice_id.empty())
            apply_resistances(game, "dragon_splice", form.splice_id, ranks);
        log_ = actor.display() + " transformed into " + form.form_id;
        // Battle_BuildGeneActionList / Battle_ApplyFormStats: dragon forms replace
        // Ryu's ability list with the form's skills terminated by Revert (0xD9 = 217),
        // except Controlled Kaiser / custom mod forms which retain human skills.
        if (!training_ && !form.custom_mod_form && form.form_id != "kaiser_controlled") {
            actor.known_skills.clear();
        }
        for (auto value : form.granted_abilities) {
            const StrId id{value};
            if (!training_ && !ability(id)) continue;
            std::erase(actor.known_skills, id);
            actor.known_skills.push_back(id);
        }
        fx_.trigger_flash(.5f, 1, .9f, .5f);
        selected_genes_.clear();
        gene_cursor_.reset();
        return true;
    }
    case Action::Herb: {
        auto it = game.inventory.items.find(kHerb);
        if (it == game.inventory.items.end() || it->second <= 0 || actor.hp == actor.max_hp) {
            log_ = actor.hp == actor.max_hp ? "Already at full HP" : "No Herbs left";
            return false;
        }
        if (--it->second == 0) game.inventory.items.erase(it);
        const auto herb = std::ranges::find_if(
            game.catalog, [](const auto& item) { return item_id(item.category, item.id) == kHerb; });
        if (herb != game.catalog.end() && herb->magnitude) {
            actor.hp += std::min<i64>(actor.max_hp - actor.hp, herb->magnitude);
            log_ = actor.display() + " used " + herb->name;
            actor.defending = false;
            return true;
        }
        cmd.kind = BattleCommandKind::Item;
        log_ = actor.display() + " used an Herb";
        break;
    }
    case Action::Defend:
        cmd.kind = BattleCommandKind::Defend;
        log_ = actor.display() + " is defending";
        break;
    case Action::Escape: {
        cmd.kind = BattleCommandKind::Escape;
        const auto result = battle_.execute_command(cmd);
        if (!result.escaped) log_ = battle_.scripted ? "Cannot escape!" : "Couldn't escape!";
        return result.executed;
    }
    }
    return battle_.execute_command(cmd).executed;
}

bool Combat::update(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    time_ += dt;
    fx_.step(dt);
    if (!battle_.active) return (pressed & (HostInputConfirm | HostInputCancel)) != 0;
    auto& actor = battle_.combatants[turns_[turn_].combatant_id - 1];
    if (pressed & HostInputCancel) {
        if (!gene_cursor_ && !skill_cursor_) action_ = Action::Escape;
        skill_cursor_.reset();
        gene_cursor_.reset();
        selected_genes_.clear();
        return false;
    }
    if (pressed & (HostInputUp | HostInputDown)) {
        const bool previous = (pressed & HostInputUp) != 0;
        if (gene_cursor_)
            *gene_cursor_ = cycle(*gene_cursor_, available_genes_.size() + 1, previous);
        else if (skill_cursor_)
            *skill_cursor_ = cycle(*skill_cursor_, actor.known_skills.size(), previous);
        else
            action_ = static_cast<Action>(cycle(static_cast<usize>(action_), actions.size(), previous));
    }
    if (!gene_cursor_ && (pressed & (HostInputLeft | HostInputRight))) select_target((pressed & HostInputLeft) != 0);
    if (!(pressed & HostInputConfirm)) return false;
    if (player_turn(game, actor)) {
        ++turn_;
        action_ = Action::Attack;
        advance(game);
    }
    // Keep the result visible until the player acknowledges it.
    return false;
}

namespace {

constexpr Vec4 navy{.043f, .09f, .16f, 1};
constexpr Vec4 gold{1, .78f, .35f, 1};
constexpr Vec4 ivory{1, .95f, .8f, 1};
constexpr Vec4 jade{.43f, .91f, .8f, 1};

void landscape(RenderFrameOutput& frame, f32 aspect) {
    for (u32 band = 0; band < 24; ++band) {
        const f32 t = static_cast<f32>(band) / 24;
        rect(frame, 0, t * .48f, 1, .021f, {.28f + t * .72f, .28f + t * .43f, .5f - .11f * t, 1}, 0);
    }
    for (i32 i = -10; i <= 10; ++i) {
        const f32 y = static_cast<f32>(i) / 10.5f;
        const f32 w = std::sqrt(1 - y * y) * .106f / aspect;
        rect(frame, .51f - w, .29f + y * .11f, 2 * w, .011f, {1, .88f, .55f, 1}, 1);
    }
    for (i32 i = 0; i < 10; ++i) {
        const f32 x = static_cast<f32>(i) * .12f;
        const f32 y = .28f + std::sin(x * 23) * .07f;
        triangle(frame, {x - .22f, .5f}, {x, y}, {x + .2f, .5f}, {.43f, .33f, .45f, 1}, 2);
        triangle(frame, {x - .12f, .5f}, {x, y + .09f}, {x + .2f, .5f}, {.2f, .26f, .33f, 1}, 3);
    }
    rect(frame, 0, .45f, 1, .23f, {.37f, .45f, .32f, 1}, 4);
    rect(frame, 0, .45f, 1, .014f, {.82f, .69f, .38f, 1}, 4);
    for (u32 i = 0; i < 80; ++i) {
        const f32 x = static_cast<f32>(i * 43 % 101) / 100;
        const f32 y = .47f + static_cast<f32>(i * 29 % 43) * .004f;
        rect(frame, x, y, .018f, .004f, {.54f, .58f, .34f, 1}, 4);
    }
}

void monster(RenderFrameOutput& frame, Vec2 feet, f32 size, f32 aspect, bool boss, u32 index) {
    const f32 h = size / 16;
    const f32 w = h / aspect;
    const Vec4 body = boss ? Vec4{.91f, .36f, .18f, 1} : Vec4{.15f, .69f, .74f, 1};
    const Vec4 tint = index % 2 == 0 ? body : Vec4{.66f, .41f, .85f, 1};
    const auto box = [&](f32 x, f32 y, f32 width, f32 height, Vec4 color) {
        rect(frame, feet.x + x * w, feet.y - y * h, width * w, height * h, color, 7);
    };
    if (boss) {
        for (f32 side : {-1.0f, 1.0f}) {
            triangle(frame, feet + Vec2{side * 3 * w, -4 * h}, feet + Vec2{side * 12 * w, -16 * h},
                     feet + Vec2{side * 9 * w, -4 * h}, {.55f, .16f, .18f, 1}, 6);
            box(side * 4 - 1, 16, 2, 8, gold);
        }
    }
    box(-6, 9, 12, 9, navy);
    box(-8, 7, 16, 6, navy);
    box(-3, 12, 7, 4, navy);
    box(-5, 8, 10, 7, tint);
    box(-7, 6, 14, 4, tint);
    box(-2, 11, 5, 5, tint);
    box(-4, 7, 3, 1, ivory);
    box(-2, 9, 2, 1, ivory);
    box(0, 6, 2, 3, navy);
    box(4, 6, 2, 3, navy);
    box(2, 3, 2, 1, navy);
}

usize party_pose(const BattleUnit& unit, StrView splice_id) {
    // Only mapped source poses may be displayed during a disc encounter.
    if (!unit.form_id) {
        const auto actor = actor_index(unit.name, 7);
        if (actor < 7) return 27u + actor;
        return std::numeric_limits<usize>::max();
    }
    if (!splice_id.empty()) {
        const auto slot = compat::dragon_sprite_slot(splice_id, splice_id);
        if (slot != std::numeric_limits<usize>::max()) return slot;
    }
    if (unit.form_id == "whelp"_id || unit.form_id == "flame_whelp"_id || unit.form_id == "frost_whelp"_id ||
        unit.form_id == "thunder_whelp"_id || unit.form_id == "radiance_whelp"_id ||
        unit.form_id == "shadow_whelp"_id || unit.form_id == "whelp_failure"_id || unit.form_id == "wildfire"_id)
        return 46;
    if (unit.form_id == "dragon"_id || unit.form_id == "trygon"_id) return 34;
    if (unit.form_id == "pygmy"_id) return 35;
    if (unit.form_id == "tiamat"_id) return 38;
    if (unit.form_id == "behemoth"_id || unit.form_id == "mammoth"_id) return 40;
    if (unit.form_id == "warrior"_id || unit.form_id == "myrmidon"_id) return 41;
    if (unit.form_id == "kaiser_controlled"_id || unit.form_id == "kaiser_berserk"_id ||
        unit.form_id == "kaiser_failure"_id || unit.form_id == "kaiser"_id)
        return 27;
    if (unit.form_id == "hybrid"_id) return 37;
    return std::numeric_limits<usize>::max();
}

const RenderImage* battle_pose(Span<const RenderImage> images, Span<const BattleAnimation> animations, usize index,
                               f32 time, f32 attack_start) {
    if (index < animations.size()) {
        const auto& clips = animations[index];
        const auto tick = static_cast<u32>(std::max(0.0f, time - attack_start) * 60);
        if (attack_start >= 0 && tick < clips.attack.duration()) return clips.attack.sample(tick);
        if (const auto* idle = clips.idle.sample(static_cast<u32>(time * 60))) return idle;
    }
    if (index >= images.size()) return nullptr;
    const auto& image = images[index];
    return image.width && image.height && !image.rgba.empty() ? &image : nullptr;
}

} // namespace

usize Combat::draw_side(RenderFrameOutput& frame, Span<const BattleUnit> side, u32 focus, f32 aspect) const {
    usize drawn = 0;
    const auto count = static_cast<f32>(side.size());
    for (usize i = 0; i < side.size(); ++i) {
        const auto& unit = side[i];
        if (!unit.alive()) continue;
        const f32 t = (static_cast<f32>(i) + .5f) / count;
        const f32 x = position_x(unit.is_party, t);
        const f32 y = .615f - .1f * t;
        const auto* source = unit.is_party ? nullptr : opponents_[i].record;
        const auto started = attack_start_[unit.id - 1];
        const RenderImage* sprite = nullptr;
        if (unit.is_party)
            sprite = battle_pose(frame.sprites, party_animations_,
                                 party_pose(unit, i < party_splices_.size() ? StrView{party_splices_[i]} : StrView{}),
                                 time_, started);
        else if (source)
            sprite = battle_pose(enemy_art_, enemy_animations_, source->sprite_id, time_, started);
        const bool boss = !unit.is_party && (!phases_.empty() || (source && source->boss));
        const f32 max_width = .36f / count;
        const f32 stride = std::sin(time_ * 4 + t * 5);
        const f32 ratio = sprite ? static_cast<f32>(sprite->width) / static_cast<f32>(sprite->height) : .8f;
        f32 ideal_height = boss ? .285f : .158f;
        if (sprite && unit.is_party) ideal_height *= static_cast<f32>(std::clamp(sprite->height, 32u, 72u)) / 52;
        const f32 height = std::min(ideal_height, max_width * aspect / ratio);
        const f32 w = height * .37f / aspect;
        rect(frame, x - w, y - .005f, 2 * w, .011f, {.09f, .18f, .17f, .71f}, 5);
        if (sprite) {
            // The battle catalog stores poses facing right.
            draw_sprite(frame, *sprite, {x, y}, height, aspect, !unit.is_party, 7);
            ++drawn;
        } else if (!training_) {
            label(frame, x - .035f, y - .08f, .022f, unit.display(), ivory);
            label(frame, x - .035f, y - .045f, .016f, "No sprite", gold);
        } else if (unit.is_party && !unit.form_id) {
            draw_actor(frame, {x, y}, height, aspect, actor_index(unit.name, static_cast<u32>(i)), true, 7, stride);
        } else {
            monster(frame, {x, y + stride * .005f}, height, aspect, boss || unit.is_party, static_cast<u32>(i));
        }
        if (unit.id == focus)
            triangle(frame, {x - .013f, y - height - .058f}, {x + .013f, y - height - .058f}, {x, y - height - .026f},
                     gold, 8);
    }
    return drawn;
}

void Combat::draw_commands(RenderFrameOutput& frame, const BattleUnit& actor, f32 scale, f32 aspect) const {
    const usize cursor = gene_cursor_.value_or(skill_cursor_.value_or(static_cast<usize>(action_)));
    usize count = actions.size();
    if (gene_cursor_) count = available_genes_.size() + 1;
    if (skill_cursor_) count = actor.known_skills.size();
    const usize first = cursor / actions.size() * actions.size();
    for (usize i = first; i < std::min(first + actions.size(), count); ++i) {
        const f32 x = (i - first < 4) ? .035f : .275f;
        const f32 y = .733f + static_cast<f32>(i % 4) * .054f;
        if (i == cursor) rect(frame, x - .009f, y, .222f, .05f, gold);
        Str title;
        if (gene_cursor_) {
            title = i == available_genes_.size() ? "Fuse" : gene_titles_[i];
            if (std::ranges::contains(selected_genes_, i)) title.insert(0, "+ ");
        } else if (skill_cursor_) {
            if (const auto* skill = ability(actor.known_skills[i])) {
                u32 cost = skill->cost;
                if (actor.is_party && actor.id >= 1u && actor.id - 1u < party_ap_rings_.size()) {
                    const auto [spirit, shaman] = party_ap_rings_[actor.id - 1u];
                    cost = compat::ability_ap_cost(skill->cost, spirit, shaman);
                }
                title = skill->name + "  " + to_string(cost) + " AP";
            }
        } else if (i == static_cast<usize>(Action::Ability) && training_) {
            const auto& spell = ability_for(training_spells_, actor);
            title = StrId{spell.id} == venom ? "Venom" : "Flare";
            title += "   " + to_string(spell.ap_cost) + " AP";
        } else {
            title = actions[i];
        }
        auto left = x;
        if (!menu_art_.empty() && !gene_cursor_ && !skill_cursor_) {
            constexpr auto icons = std::to_array<u32>({0, 1, 3, 1, 1, 2, 4, 6});
            draw_command(frame, menu_art_, aspect, icons[i], i == cursor, x, y + .004f, .042f * scale);
            left += .05f * scale / aspect;
        }
        const auto text_size = title.size() > 14 ? .025f : .033f;
        label(frame, left, y + .005f, text_size * scale, title, i == cursor ? navy : ivory);
    }
    const auto& target = battle_.combatants[target_];
    label(frame, .038f, .029f, .042f * scale, target.name, ivory);
    label(frame, .038f, .087f, .03f * scale, to_string(target.hp) + " / " + to_string(target.max_hp) + " HP", gold);
    rect(frame, .038f, .134f, .25f, .008f, {.21f, .23f, .35f, 1});
    rect(frame, .038f, .134f, .25f * static_cast<f32>(target.hp) / static_cast<f32>(target.max_hp), .008f, gold);

    const usize current = actor.id - 1;
    const usize begin = current / 4 * 4;
    for (usize i = begin; i < std::min(begin + 4, party_size_); ++i) {
        const auto& member = battle_.combatants[i];
        const f32 y = .736f + static_cast<f32>(i - begin) * .054f;
        const Vec4 ink = i == current ? jade : ivory;
        label(frame, .552f, y, .031f * scale, member.display(), ink);
        label(frame, .697f, y, .031f * scale, to_string(member.hp) + " HP", ink);
        label(frame, .84f, y, .031f * scale, to_string(member.ap) + " AP", ink);
    }
    label(frame, .035f, .954f, .025f * scale, "Up / Down   Command     Left / Right   Target     Confirm   Act", jade);
}

void Combat::draw(RenderFrameOutput& frame, f32 aspect) const {
    const f32 scale = std::clamp(aspect * .75f, .26f, 1.0f);
    frame.status_banner = log_;
    if (training_) landscape(frame, aspect);
    const auto units = Span<const BattleUnit>{battle_.combatants};
    const u32 active = battle_.active ? turns_[turn_].combatant_id : 0;
    const auto heroes = draw_side(frame, units.first(party_size_), active, aspect);
    frame.counters.emplace_back("party_art", heroes);
    const auto drawn = draw_side(frame, units.subspan(party_size_), battle_.active ? units[target_].id : 0, aspect);
    const auto* foe = battle_.active ? opponents_[target_ - party_size_].record : nullptr;
    frame.counters.emplace_back("enemy", foe ? foe->id : 0);
    frame.counters.emplace_back("enemy_art", drawn);
    frame.counters.emplace_back("bosses", bosses.bosses.size());
    frame.counters.emplace_back("stolen", stolen_);
    frame.counters.emplace_back("learned", learned_);
    frame.counters.emplace_back("can_learn", battle_.active && !units[target_].examinable_skills.empty());
    if (party_size_) {
        frame.counters.emplace_back("hp", units.front().hp);
        frame.counters.emplace_back("ap", units.front().ap);
    }
    const bool any_transformed =
        std::ranges::any_of(units.first(party_size_), [](const BattleUnit& u) { return static_cast<bool>(u.form_id); });
    frame.counters.emplace_back("transformed", any_transformed ? 1 : 0);
    frame.counters.emplace_back("reactions", reactions_);
    frame.counters.emplace_back("enemy_hp", battle_.active ? units[target_].hp : 0);
    for (const auto& popup : fx_.popups) {
        label(frame, popup.world_pos.x, .34f - popup.world_pos.y * .11f, .065f * scale, to_string(-popup.value),
              popup.critical ? gold : ivory);
    }
    const auto& flash = fx_.flash;
    if (flash.intensity > 0) rect(frame, 0, 0, 1, .65f, {flash.r, flash.g, flash.b, flash.intensity}, 9);
    rect(frame, 0, 0, 1, .172f, navy);
    rect(frame, 0, .172f, 1, .004f, gold);
    rect(frame, 0, .65f, 1, .35f, navy);
    rect(frame, 0, .65f, 1, .004f, gold);
    label(frame, .413f, .03f, .032f * scale, "ROUND   " + to_string(battle_.round_number), jade);
    if (!battle_.active) {
        label(frame, .037f, .726f, .036f * scale, log_, gold);
        label(frame, .037f, .86f, .033f * scale, "Confirm to continue", ivory);
        return;
    }
    const auto& actor = units[active - 1];
    frame.counters.emplace_back("actor_id", actor_index(actor.name, 7));
    const Str turn = turns_[turn_].is_ex_turn ? "   EX TURN" : "   TURN";
    label(frame, .702f, .03f, .036f * scale, actor.display() + turn, gold);
    const auto* skill = skill_cursor_ ? ability(actor.known_skills[*skill_cursor_]) : nullptr;
    StrView text = log_;
    if (skill && !skill->description.empty()) text = skill->description;
    if (gene_cursor_ && *gene_cursor_ < gene_descriptions_.size() && !gene_descriptions_[*gene_cursor_].empty())
        text = gene_descriptions_[*gene_cursor_];
    label(frame, .413f, .09f, text.size() > 35 ? .024f * scale : .031f * scale, text, ivory);
    draw_commands(frame, actor, scale, aspect);
}

} // namespace bof3
