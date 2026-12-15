#include "battle.hpp"

#include <bof3/rpg_formulas.hpp>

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

using engine::sim::BlendMode;
using engine::sim::RenderFrameOutput;
using std::to_string;

constexpr auto actions = std::to_array<StrView>(
    {"Attack", "Ability", "Examine", "Pilfer", "Dragon Genes", "Item", "Defend", "Escape", "Equip"});
constexpr StrId venom = "bmagic011"_id;
constexpr u32 kAbilityWeretiger = 64u;
constexpr u32 kAbilityRevert = 217u;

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

const Item* find_catalog_item(const Session& game, u64 proto_id) {
    const auto it = std::ranges::find_if(
        game.catalog, [proto_id](const Item& item) { return item_id(item.category, item.id) == proto_id; });
    return it == game.catalog.end() ? nullptr : &*it;
}

StrId gear_slot_for(const Session& game, const ItemDef& item) {
    if (const auto* record = find_catalog_item(game, item.proto_id)) {
        switch (record->slot) {
        case 2:
            return "shield"_id;
        case 3:
            return "head"_id;
        case 10:
        case 11:
            return {};
        default:
            break;
        }
    }
    switch (item.category) {
    case ItemCategory::Weapon:
        return "weapon"_id;
    case ItemCategory::Armor:
        return "armor"_id;
    case ItemCategory::Accessory:
        return StrId{item.id};
    default:
        return {};
    }
}

bool actor_can_equip(const Session& game, entt::entity actor, u64 proto_id) {
    const auto* record = find_catalog_item(game, proto_id);
    if (!record) return true;
    const auto* who = game.world.registry().try_get<MemberName>(actor);
    if (!who) return true;
    const auto member = character_record(who->name);
    if (!member) return true;
    return (record->eligible & (1u << *member)) != 0;
}

std::pair<bool, bool> detect_ap_rings(const Session& game, entt::entity member) {
    if (const auto* st = game.world.registry().try_get<ActorStats>(member)) {
        const bool spirit =
            std::ranges::contains(st->equipment, item_id(3, kAccessorySpiritRing), &EquipmentSlot::item_proto_id);
        const bool shaman =
            std::ranges::contains(st->equipment, item_id(3, kAccessoryShamansRing), &EquipmentSlot::item_proto_id);
        return {spirit, shaman};
    }
    return {false, false};
}

BattleUnit party_unit(Session& game, usize index, bool adult_era) {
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
    unit.adult_form = adult_era && (unit.name == "Ryu" || unit.name == "Nina" || unit.name == "Rei");
    unit.form_id = unit.name == "Whelp" ? "whelp"_id : StrId{};
    if (const auto* prog = registry.try_get<CharacterProgression>(member)) {
        if (prog->poisoned) unit.statuses.apply("status.poison"_id, 99u, 1);
        if (prog->blind) unit.statuses.apply("status.blind"_id, 3u, 1);
        if (prog->confused) unit.statuses.apply("status.confused"_id, 3u, 1);
        if (prog->asleep) unit.statuses.apply("status.sleep"_id, 3u, 1);
        if (prog->egg) unit.statuses.apply("status.egg"_id, 3u, 1);
        if (prog->berserk) {
            unit.berserk = true;
            unit.statuses.apply("status.berserk"_id, 99u, 1);
        }
    }
    for (u64 skill : available_abilities(game, member)) unit.known_skills.emplace_back(skill);
    return unit;
}

// Preserves human HP, resistances, and merged Fusion allies across dragon/weretiger transforms.
struct DragonTemplate {
    BattleUnit human;
    std::array<u8, 9> resistances;
    i64 upkeep;
    std::vector<usize> merged_allies{};
};

bool restore_form(Session& game, BattleSession& battle, BattleUnit& unit, std::array<u8, 9>& ranks, Str& splice) {
    auto& registry = game.world.registry();
    const auto member = game.roster.active[unit.id - 1];
    auto* saved = registry.try_get<DragonTemplate>(member);
    if (!saved) return false;
    for (const usize ally_idx : saved->merged_allies) {
        if (ally_idx < battle.combatants.size()) battle.combatants[ally_idx].merged_into_fusion = false;
    }
    const bool was_form_berserk = unit.weretiger || unit.form_id == "kaiser_berserk"_id;
    saved->human.ap = unit.ap;
    saved->human.statuses = std::move(unit.statuses);
    if (was_form_berserk) saved->human.statuses.remove("status.berserk"_id);
    saved->human.defending = false;
    saved->human.berserk = saved->human.statuses.has("status.berserk"_id);
    saved->human.weretiger = false;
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
    if (count == 0) return 0;
    if (previous) return index == 0 ? count - 1 : index - 1;
    return index + 1 == count ? 0 : index + 1;
}

bool is_revive_ability(const Ability& skill) {
    return skill.name == "Raise Dead" || skill.name == "Resurrect" || skill.name == "Benediction";
}

bool is_ally_ability(const Ability& skill) {
    if (skill.id == kAbilityRevert || skill.id == kAbilityWeretiger || skill.name == "Weretiger") return false;
    if (skill.name == "Steal" || skill.name == "Pilfer" || skill.name == "Watch Enemy" || skill.name == "Unmotivate" ||
        skill.name == "Bad back" || skill.name == "Noting")
        return false;
    return (skill.flags & 0x20u) == 0u;
}

bool is_revive_item(const Item* record, const ItemDef* def) {
    if (record && record->effect == 13u) return true;
    StrView name{};
    if (record)
        name = record->name;
    else if (def)
        name = def->id;
    return name == "Ammonia" || name == "Life Shard" || name.find("Revive") != StrView::npos;
}

bool is_offensive_item(const Item* record, const ItemDef* def) {
    if (!record) return false;
    if (is_revive_item(record, def)) return false;
    if (record->elements != 0u || record->pwr > 0) return true;
    const StrView name = record->name;
    return name == "Molotov" || name == "Dynamite" || name == "Napalm" || name == "Icicle" || name == "Flash" ||
           name == "Taser" || name == "Firecracker" || name == "Croc Tear";
}

i64 item_heal_value(const Item* record, u64 proto_id) {
    if (record && record->magnitude > 0u) return static_cast<i64>(record->magnitude);
    if (proto_id == kHerb) return 40;
    if (!record) return 40;
    switch (record->effect) {
    case 416:
    case 426:
        return 1;
    case 369:
        return 5;
    case 1:
    case 417:
    case 427:
        return 20;
    case 2:
    case 419:
        return 40;
    case 422:
    case 424:
    case 430:
        return 80;
    case 3:
    case 5:
        return 100;
    case 425:
    case 435:
        return 240;
    case 4:
    case 14:
    case 436:
        return 99999;
    default:
        return 40;
    }
}

i64 item_ap_value(const Item* record) {
    if (!record) return 0;
    switch (record->effect) {
    case 420:
    case 429:
        return record->magnitude ? static_cast<i64>(record->magnitude) : 5;
    case 6:
    case 431:
        return record->magnitude ? static_cast<i64>(record->magnitude) : 20;
    case 7:
        return record->magnitude ? static_cast<i64>(record->magnitude) : 100;
    default:
        break;
    }
    if (record->name == "Wisdom Seed") return 20;
    if (record->name == "Wisdom Fruit") return 100;
    return 0;
}

bool item_cures_status(const Item* record) {
    if (!record) return false;
    if (record->effect == 9u || record->effect == 12u || record->effect == 14u || record->effect == 428u ||
        record->effect == 436u)
        return true;
    const StrView name = record->name;
    return name == "Antidote" || name == "Panacea" || name == "Eye Drops" || name == "Smelling Salts" ||
           name == "Remedy";
}

bool item_targets_all_allies(const Item* record) {
    if (!record) return false;
    return record->effect == 5u || record->effect == 14u || record->effect == 424u || record->effect == 425u ||
           record->effect == 428u || record->effect == 435u || record->effect == 436u || (record->flags & 0x10u) != 0u;
}

BlendMode decode_blend(u8 mode) noexcept {
    switch (mode) {
    case 0u:
        return BlendMode::Alpha;
    case 2u:
        return BlendMode::Subtractive;
    case 3u:
        return BlendMode::QuarterAdditive;
    default:
        return BlendMode::Additive;
    }
}

std::pair<Vec4, BlendMode> vfx_style_for(u32 elements, bool aid) {
    if (aid) return {{0.38f, 0.96f, 0.78f, 0.85f}, BlendMode::Additive};
    if (elements & kElementFire) return {{1.0f, 0.45f, 0.14f, 0.88f}, BlendMode::Additive};
    if (elements & kElementFrost) return {{0.34f, 0.82f, 1.0f, 0.88f}, BlendMode::Additive};
    if (elements & kElementElectric) return {{1.0f, 0.94f, 0.32f, 0.90f}, BlendMode::Additive};
    if (elements & kElementEarth) return {{0.84f, 0.58f, 0.24f, 0.82f}, BlendMode::QuarterAdditive};
    if (elements & kElementWind) return {{0.42f, 0.98f, 0.64f, 0.84f}, BlendMode::Additive};
    if (elements & kElementHoly) return {{1.0f, 0.96f, 0.80f, 0.92f}, BlendMode::Additive};
    if (elements & (kElementPsionic | kElementStatus | kElementDeath))
        return {{0.56f, 0.22f, 0.76f, 0.78f}, BlendMode::Subtractive};
    return {{0.95f, 0.82f, 0.42f, 0.84f}, BlendMode::Additive};
}

} // namespace

void Combat::use_training_catalog() {
    if (!training_spells_.spells.empty()) return;
    bosses.register_default_bosses();
    training_spells_.register_all_124_bmagic_effects();
}

void Combat::configure(const GameContent& host) {
    campaign_ = &host.campaign;
    enemy_art_ = host.enemies;
    menu_art_ = host.art;
    party_animations_ = host.party_animations;
    enemy_animations_ = host.enemy_animations;
    boss_overlays_ = host.boss_overlays;
    spell_effects_ = host.spell_effects;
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
    if (!boss_overlays_.empty() && (foe.boss || foe.special_id != 0u)) {
        const auto by_special = std::ranges::find_if(boss_overlays_, [&](const BossOverlayRecord& rec) {
            return foe.special_id != 0u && (rec.special_id == foe.special_id || rec.id == foe.special_id);
        });
        if (by_special != boss_overlays_.end()) {
            state.overlay = &*by_special;
        } else if (foe.boss) {
            state.overlay = &boss_overlays_[foe.id % boss_overlays_.size()];
        }
    }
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
    auto chosen = static_cast<usize>(seed % formations.size());
    if (!grid.formations.empty() && grid.formation_weights.size() == formations.size()) {
        u64 total_weight = 0u;
        for (const u32 weight : grid.formation_weights) total_weight += weight;
        if (total_weight > 0u) {
            u64 roll = seed % total_weight;
            for (usize i = 0; i < grid.formation_weights.size(); ++i) {
                if (roll < grid.formation_weights[i]) {
                    chosen = i;
                    break;
                }
                roll -= grid.formation_weights[i];
            }
        }
    }
    const auto& group = formations[chosen];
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
    battle_items_.clear();
    battle_item_labels_.clear();
    battle_item_descriptions_.clear();
    battle_item_ally_.clear();
    battle_item_revive_.clear();
    battle_gear_.clear();
    battle_gear_labels_.clear();
    battle_gear_descriptions_.clear();
    active_vfx_.clear();
    exp_snapshots_.clear();
    pending_flash_.reset();
    gene_cursor_.reset();
    skill_cursor_.reset();
    item_cursor_.reset();
    equip_cursor_.reset();
    stolen_ = learned_ = 0;
    impacts_ = boss_music_ = signal_ = reactions_ = spell_fx_count_ = 0;
    hit_shake_timer_ = 0.0f;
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
    party_pajamas_.assign(party_size_, false);
    const bool adult_era = adult_era_ || game.story.chapter.value_or(game.progress.chapter_index) >= 10u;
    std::vector<BattleUnit> units;
    units.reserve(party_size_ + (boss || !game.grid ? 1 : game.grid->units.size()));
    for (usize i = 0; i < party_size_; ++i) {
        const auto member = game.roster.active[i];
        game.world.registry().remove<DragonTemplate>(member);
        party_ap_rings_[i] = detect_ap_rings(game, member);
        if (const auto* appearance = game.world.registry().try_get<FieldAppearance>(member)) {
            party_pajamas_[i] = appearance->character == FieldAppearance::ryu_pajamas;
        }
        auto unit = party_unit(game, i, adult_era);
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
    battle_.guaranteed_escape =
        training_ || game.area.area_id == "dev_gym" || (game.grid && game.grid->guaranteed_escape);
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
    ally_target_ = 0;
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

Vec2 Combat::unit_screen_pos(const BattleUnit& unit) const {
    const usize offset = unit.is_party ? 0 : party_size_;
    const usize count = std::max<usize>(1u, unit.is_party ? party_size_ : battle_.combatants.size() - party_size_);
    const f32 t = (static_cast<f32>(unit.id - 1 - offset) + .5f) / static_cast<f32>(count);
    return {position_x(unit.is_party, t), .56f - .1f * t};
}

void Combat::queue_flash(Vec4 color, f32 alpha, f32 decay, BlendMode blend) {
    pending_flash_ = ScreenFlashRequest{color, alpha, decay, blend};
    fx_.trigger_flash(color.r, color.g, color.b, alpha * 0.65f);
}

void Combat::trigger_spell_vfx(const BattleUnit& caster, const BattleUnit& target, u32 spell_id, u32 elements, bool aid,
                               bool targets_all) {
    auto [color, blend] = vfx_style_for(elements, aid);
    f32 duration = 0.45f;
    u32 rings = targets_all ? 4u : 3u;
    if (!spell_effects_.empty()) {
        const auto by_id = std::ranges::find_if(
            spell_effects_, [spell_id](const SpellEffectRecord& rec) { return rec.id == spell_id; });
        const auto& rec = by_id != spell_effects_.end()
                              ? *by_id
                              : spell_effects_[static_cast<usize>(spell_id) % spell_effects_.size()];
        if (!aid && elements == 0u) {
            color = rec.color;
            blend = decode_blend(rec.blend_mode);
        }
        duration = std::clamp(rec.duration, 0.25f, 0.90f);
        targets_all = targets_all || rec.targets_all;
    }
    ++spell_fx_count_;
    active_vfx_.push_back(ActiveSpellVfx{
        spell_id,
        unit_screen_pos(caster),
        unit_screen_pos(target),
        color,
        blend,
        0.0f,
        duration,
        targets_all,
        rings,
    });
    queue_flash(color, targets_all ? 0.42f : 0.28f, 3.8f, blend);
}

void Combat::select_target(bool previous) {
    const usize count = battle_.combatants.size() - party_size_;
    if (count == 0) return;
    for (usize step = 0; step < count; ++step) {
        target_ = party_size_ + cycle(target_ - party_size_, count, previous);
        if (battle_.combatants[target_].alive()) return;
    }
}

void Combat::select_ally(bool previous, bool allow_dead) {
    if (party_size_ == 0) return;
    for (usize step = 0; step < party_size_; ++step) {
        ally_target_ = cycle(ally_target_, party_size_, previous);
        const auto& unit = battle_.combatants[ally_target_];
        if (unit.merged_into_fusion) continue;
        if (allow_dead || unit.alive()) return;
    }
}

bool Combat::targeting_ally(const Session&, const BattleUnit& actor) const {
    if (skill_cursor_ && *skill_cursor_ < actor.known_skills.size()) {
        const auto* skill = ability(actor.known_skills[*skill_cursor_]);
        return skill && is_ally_ability(*skill);
    }
    if (item_cursor_ && *item_cursor_ < battle_item_ally_.size()) {
        return battle_item_ally_[*item_cursor_];
    }
    return action_ == Action::Herb && !gene_cursor_ && !equip_cursor_;
}

bool Combat::targeting_dead_ally(const Session&, const BattleUnit& actor) const {
    if (skill_cursor_ && *skill_cursor_ < actor.known_skills.size()) {
        const auto* skill = ability(actor.known_skills[*skill_cursor_]);
        return skill && is_revive_ability(*skill);
    }
    if (item_cursor_ && *item_cursor_ < battle_item_revive_.size()) {
        return battle_item_revive_[*item_cursor_];
    }
    return false;
}

void Combat::tick_actor_turn_end(BattleUnit& unit) {
    if (!unit.alive() || !unit.statuses.has("status.poison"_id) || unit.hp <= 1) return;
    const i64 dmg = std::min<i64>(unit.hp - 1, std::max<i64>(1, unit.max_hp / 16));
    unit.hp -= dmg;
    const f32 x = unit_screen_pos(unit).x;
    std::erase_if(fx_.popups, [x](const auto& popup) { return popup.world_pos.x == x; });
    fx_.emit_damage({x, 0, 0}, dmg, false);
}

void Combat::auto_party_turn(Session& game, BattleUnit& actor) {
    if (actor.berserk || actor.statuses.has("status.berserk"_id)) {
        if (!battle_.combatants[target_].alive()) select_target(false);
        const auto& enemy = battle_.combatants[target_];
        BattleCommand cmd{BattleCommandKind::Attack, actor.id, enemy.id, {}, {}, 0};
        if (actor.form_id == "kaiser_berserk"_id && !training_ && !actor.known_skills.empty()) {
            // Kaiser Berserk prioritizes offensive dragon skills before basic attacks.
            for (const StrId sid : actor.known_skills) {
                const auto* sk = ability(sid);
                if (!sk || sk->id == kAbilityRevert || is_ally_ability(*sk)) continue;
                if (std::cmp_greater_equal(actor.ap, sk->cost) && (battle_.rng.ai().next_u32() & 1u) != 0u) {
                    if (cast(game, cmd, *sk)) return;
                }
            }
        }
        hit(game, cmd);
        return;
    }

    // Confused party members strike a random living combatant on either side.
    std::vector<u32> candidates;
    candidates.reserve(battle_.combatants.size());
    for (const auto& unit : battle_.combatants) {
        if (unit.alive() && unit.id != actor.id) candidates.push_back(unit.id);
    }
    if (candidates.empty()) return;
    const u32 chosen = candidates[static_cast<usize>(battle_.rng.ai().range(0, candidates.size() - 1))];
    BattleCommand cmd{BattleCommandKind::Attack, actor.id, chosen, {}, {}, 0};
    hit(game, cmd);
    log_ = actor.display() + " attacks in confusion!";
}

// Consume automatic turns until the next manually controllable party member or the end of combat.
void Combat::advance(Session& game) {
    while (true) {
        rewards_ = battle_.evaluate_outcome();
        if (!battle_.active) {
            settle(game);
            return;
        }
        if (turn_ == turns_.size()) {
            for (auto& unit : battle_.combatants) {
                for (auto& inst : unit.statuses.active) {
                    if (inst.remaining_turns > 0u) --inst.remaining_turns;
                }
                std::erase_if(unit.statuses.active, [](const StatusInstance& s) { return s.remaining_turns == 0u; });
                if (!unit.weretiger && unit.form_id != "kaiser_berserk"_id && !unit.statuses.has("status.berserk"_id))
                    unit.berserk = false;
                if (!unit.is_party || !unit.form_id) continue;
                // Battle_StepBattlers in battle/03/battle_round_end.c.
                const auto member = game.roster.active[unit.id - 1];
                const auto* form = game.world.registry().try_get<DragonTemplate>(member);
                if (!form || form->upkeep <= 0) continue;
                if (unit.ap < form->upkeep)
                    restore_form(game, battle_, unit, party_resistances_[unit.id - 1], party_splices_[unit.id - 1]);
                else
                    unit.ap -= form->upkeep;
            }
            // Chain formation shares the active leader's AGL with all living party members for turn order.
            std::vector<i32> saved_agl;
            if (game.roster.formation == FormationKind::Chain && party_size_ > 1u) {
                i32 leader_agl = battle_.combatants[0].agl;
                if (!battle_.combatants[0].alive()) {
                    for (usize i = 0; i < party_size_; ++i) {
                        if (battle_.combatants[i].alive()) {
                            leader_agl = battle_.combatants[i].agl;
                            break;
                        }
                    }
                }
                saved_agl.resize(party_size_);
                for (usize i = 0; i < party_size_; ++i) {
                    saved_agl[i] = battle_.combatants[i].agl;
                    if (battle_.combatants[i].alive()) battle_.combatants[i].agl = leader_agl;
                }
            }
            turns_ = battle_.compute_turn_order();
            if (!saved_agl.empty()) {
                for (usize i = 0; i < party_size_; ++i) battle_.combatants[i].agl = saved_agl[i];
            }
            ++battle_.round_number;
            turn_ = 0;
        }
        BattleUnit& unit = battle_.combatants[turns_[turn_].combatant_id - 1];
        if (!unit.alive()) {
            ++turn_;
            continue;
        }
        if (unit.statuses.has("status.sleep"_id) || unit.statuses.has("status.egg"_id) ||
            unit.statuses.has("status.paralyzed"_id) || unit.statuses.has("status.petrified"_id)) {
            tick_actor_turn_end(unit);
            ++turn_;
            continue;
        }
        if (unit.is_party) {
            if (unit.berserk || unit.statuses.has("status.berserk"_id) || unit.statuses.has("status.confused"_id)) {
                auto_party_turn(game, unit);
                tick_actor_turn_end(unit);
                ++turn_;
                continue;
            }
            if (!battle_.combatants[target_].alive()) select_target(false);
            ally_target_ = unit.id - 1;
            return;
        }
        enemy_turn(game, unit);
        tick_actor_turn_end(unit);
        ++turn_;
    }
}

void Combat::settle(Session& game) {
    u32 gained = 0;
    exp_snapshots_.clear();
    rewards_.level_ups.clear();
    rewards_.dropped_item_names.clear();
    for (usize i = 0; i < party_size_; ++i) {
        auto& unit = battle_.combatants[i];
        if (unit.form_id) restore_form(game, battle_, unit, party_resistances_[i], party_splices_[i]);
        const auto member = game.roster.active[i];
        auto& stats = game.world.registry().get<ActorStats>(member);
        stats.hp = std::min(stats.max_hp, unit.hp);
        if (unit.form_id && unit.max_hp > 0 && unit.max_hp != stats.max_hp)
            stats.hp = scaled_hp(unit.hp, static_cast<f64>(stats.max_hp) / static_cast<f64>(unit.max_hp));
        stats.ap = unit.ap;

        auto& prog = game.world.registry().get_or_emplace<CharacterProgression>(member);
        prog.poisoned = unit.alive() && unit.statuses.has("status.poison"_id);
        prog.blind = unit.statuses.has("status.blind"_id);
        prog.confused = unit.statuses.has("status.confused"_id);
        prog.asleep = unit.statuses.has("status.sleep"_id);
        prog.egg = unit.statuses.has("status.egg"_id);
        prog.berserk = unit.berserk || unit.statuses.has("status.berserk"_id);
        char_clear_status(&prog, false);

        if (rewards_.victory && unit.alive()) {
            const ActorStats before_stats = stats;
            std::vector<u64> before_skills;
            if (const auto* book = game.world.registry().try_get<AbilityBook>(member))
                before_skills = book->learned_ids;
            const u32 lv_gained =
                grant_experience(game.world, member, rewards_.total_exp, {}, game.masters, game.prototypes);
            gained += lv_gained;
            if (lv_gained > 0u) {
                LevelUpRecord rec;
                rec.name = unit.display();
                rec.old_level = before_stats.level;
                rec.new_level = stats.level;
                rec.d_hp = stats.max_hp - before_stats.max_hp;
                rec.d_ap = stats.max_ap - before_stats.max_ap;
                rec.d_pwr = static_cast<i32>(stats.pwr - before_stats.pwr);
                rec.d_def = static_cast<i32>(stats.def - before_stats.def);
                rec.d_agl = static_cast<i32>(stats.agl - before_stats.agl);
                rec.d_int = static_cast<i32>(stats.intel - before_stats.intel);
                if (const auto* book = game.world.registry().try_get<AbilityBook>(member)) {
                    for (const u64 sid : book->learned_ids) {
                        if (std::ranges::contains(before_skills, sid)) continue;
                        if (const auto* sk = ability(StrId{sid}))
                            rec.learned_skills.push_back(sk->name);
                        else
                            rec.learned_skills.push_back("Skill " + to_string(sid));
                    }
                }
                rewards_.level_ups.push_back(std::move(rec));
            }
        }
        exp_snapshots_.push_back(MemberExpSnapshot{
            unit.display(),
            stats.level,
            char_get_exp_progress(game.world, member, game.prototypes),
            unit.alive(),
        });
    }
    if (!rewards_.victory) {
        log_ = rewards_.game_over ? "Defeat" : "Escaped";
        if (rewards_.game_over) queue_flash({0.75f, 0.08f, 0.10f, 1.0f}, 0.55f, 1.6f, BlendMode::Alpha);
        return;
    }
    game.inventory.zenny += rewards_.total_zenny;
    for (const auto& foe : opponents_) {
        if (!foe.record || foe.fled) continue;
        const auto& loot = foe.record->drop;
        if (loot.id && loot.rate && (battle_.rng.drops().next_u32() & 255u) < drop_chance(loot))
            rewards_.dropped_items.emplace_back(item_id(loot.category, loot.id));
    }
    for (const auto item : rewards_.dropped_items) {
        ++game.inventory.items[item.hash];
        rewards_.dropped_item_names.push_back(loot_name(game.items, item.hash));
    }
    apply_caps_to_inventory(game.world, game.inventory);
    if (std::ranges::all_of(opponents_, &Opponent::fled)) return;
    log_ = "Victory   +" + to_string(rewards_.total_exp) + " EXP   +" + to_string(rewards_.total_zenny) + " Zenny";
    for (const auto& item_name : rewards_.dropped_item_names) log_ += "   " + item_name;
    if (gained) log_ += "   Level up!";
}

void Combat::hit(Session& game, BattleCommand cmd) {
    auto& attacker = battle_.combatants[cmd.actor_id - 1];
    auto& target = battle_.combatants[cmd.target_id - 1];
    if (!target.is_party && mine_worker(opponents_[target.id - 1 - party_size_].record)) {
        log_ = "Select Ability, then Whelp Breath";
        return;
    }
    attack_start_[cmd.actor_id - 1] = time_;

    // Blind gives a 35% miss rate on physical attacks unless target is incapacitated.
    Opt<StatusInstance> saved_blind;
    const bool physical_hit = cmd.kind == BattleCommandKind::Attack;
    if (physical_hit && attacker.statuses.has("status.blind"_id) && !target.statuses.has("status.sleep"_id) &&
        !target.statuses.has("status.egg"_id)) {
        if (battle_.rng.battle().next_u32() % 100u < 35u) {
            log_ = attacker.display() + " missed";
            return;
        }
        const auto it = std::ranges::find(attacker.statuses.active, "status.blind"_id, &StatusInstance::status_id);
        if (it != attacker.statuses.active.end()) {
            saved_blind = *it;
            attacker.statuses.active.erase(it);
        }
    }

    const i64 before = target.hp;
    const auto result = battle_.execute_command(cmd, &training_spells_);
    if (saved_blind) attacker.statuses.active.push_back(*saved_blind);
    if (!result.hit) {
        if (!target.is_party) log_ = target.name + " evaded";
        return;
    }
    if (physical_hit) target.statuses.remove("status.egg"_id);

    auto damage = result.damage;
    if (damage > 0) {
        damage = std::max<i64>(0, evaluate_cap_rule(game.world, "bof3.luau_damage_mod"_id, damage));
        target.hp = std::max<i64>(0, before - damage);
        hit_shake_timer_ = 0.22f;
    }
    const f32 x = unit_screen_pos(target).x;
    // Automatic turns can hit the same unit several times in one frame.
    std::erase_if(fx_.popups, [x](const auto& popup) { return popup.world_pos.x == x; });
    ++impacts_;
    fx_.emit_damage({x, 0, 0}, damage, result.critical);
    if (result.critical) queue_flash({1.0f, 0.82f, 0.30f, 1.0f}, 0.42f, 4.5f, BlendMode::Additive);
    if (target.is_party) {
        if (!target.alive() && target.form_id)
            restore_form(game, battle_, target, party_resistances_[target.id - 1], party_splices_[target.id - 1]);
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
        (elements & 31u) ? static_cast<f64>(element_damage_percent(norm, static_cast<u16>(elements))) / 100.0 : 1.0;
    if (physical && (elements & 32u)) factor *= holy[norm[5]];
    return factor;
}

bool status_hit(BattleSession& battle, const BattleUnit& actor, const BattleUnit& target, Span<const u8> ranks,
                const Ability& skill) {
    const auto mask = static_cast<u16>(skill.elements | ((skill.ability_flags & 1u) << 8u));
    const auto rate = element_status_hit_percent(normalized_ranks(ranks), mask);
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
        const i64 amount = -static_cast<i64>(calculate_heal_amount(power, intl, norm[5]));
        target.hp += std::clamp(amount, -target.hp, target.max_hp - target.hp);
    } else if (name == "Cure" || name == "Rest" || name == "Snooze") {
        target.hp += std::min<i64>(target.max_hp - target.hp, spell.power);
        if (name == "Rest" || name == "Snooze") target.ap += std::min<i64>(target.max_ap - target.ap, 1);
    } else if (name == "Raise Dead" || name == "Resurrect" || name == "Benediction") {
        target.hp = name == "Raise Dead" ? 1 : target.max_hp;
        target.statuses.active.clear();
        target.berserk = false;
    } else if (name == "Purify" || name == "Remedy") {
        target.statuses.active.clear();
        if (!target.weretiger && target.form_id != "kaiser_berserk"_id) target.berserk = false;
    } else if (name == "Protect" || name == "Shield") {
        target.def = stat(target.def * (1.0 + spell.power / 100.0));
        target.statuses.apply("status.shield"_id, 4u, static_cast<i32>(spell.power));
    } else if (name == "Speed" || name == "Celerity") {
        target.agl = stat(target.agl * (1.0 + spell.power / 100.0));
        target.statuses.apply("status.speed_up"_id, 4u, static_cast<i32>(spell.power));
    } else if (name == "Might" || name == "War Shout" || name == "Focus" || name == "Steroids") {
        target.pwr = stat(target.pwr * (1.0 + spell.power / 100.0));
        target.statuses.apply("status.might"_id, 4u, static_cast<i32>(spell.power));
    } else if (name == "Enlighten" || name == "Meditation") {
        target.intl = stat(target.intl * (1.0 + spell.power / 100.0));
    } else if (name == "Last Resort") {
        target.pwr = stat(target.pwr + static_cast<f64>(target.def));
        target.def = 0;
    } else if (name == "Barrier" || name == "Resist") {
        target.statuses.apply("status.barrier"_id, 3);
    } else if (name == "Transfer") {
        target.ap += std::min<i64>(target.max_ap - target.ap, spell.power);
    } else if (name == "Berserk" || name == "Rage") {
        target.berserk = true;
        target.statuses.apply("status.berserk"_id, 3u, 1);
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
        unit.statuses.apply("status.poison"_id, 5);
    } else if (name == "Egg" || name == "Turn Egg" || name == "Omelette") {
        unit.statuses.apply("status.egg"_id, 3);
    } else if (name == "Berserk" || name == "Rage") {
        unit.berserk = true;
        unit.statuses.apply("status.berserk"_id, 3);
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
        ap_cost = ability_ap_cost(skill.cost, spirit, shaman);
    }
    if (std::cmp_less(actor.ap, ap_cost) || ((skill.ability_flags & 4u) && actor.statuses.has("status.silence"_id))) {
        if (actor.is_party) log_ = actor.statuses.has("status.silence"_id) ? "Silenced" : "Not enough AP";
        return false;
    }
    if (skill.id == kAbilityRevert && actor.is_party) {
        if (!restore_form(game, battle_, actor, party_resistances_[actor.id - 1], party_splices_[actor.id - 1])) {
            log_ = "Already in human form";
            return false;
        }
        actor.ap -= ap_cost;
        trigger_spell_vfx(actor, actor, skill.id, kElementHoly, true, false);
        log_ = actor.display() + " used " + skill.name;
        return true;
    }
    if ((skill.id == kAbilityWeretiger || skill.name == "Weretiger") && actor.is_party) {
        if (actor.weretiger || actor.form_id) {
            log_ = "Already transformed";
            return false;
        }
        auto& ranks = party_resistances_[actor.id - 1];
        if (!training_) {
            const auto member = game.roster.active[actor.id - 1];
            game.world.registry().emplace_or_replace<DragonTemplate>(member, actor, ranks, 0);
        }
        actor.ap -= ap_cost;
        actor.weretiger = true;
        actor.berserk = true;
        actor.form_id = "weretiger"_id;
        actor.pwr = stat(actor.pwr * 2.0);
        actor.agl = stat(actor.agl * 1.5);
        actor.def = stat(actor.def * 1.2);
        actor.defending = false;
        actor.statuses.apply("status.berserk"_id, 99u, 1);
        trigger_spell_vfx(actor, actor, skill.id, kElementFire, false, false);
        queue_flash({1.0f, 0.35f, 0.18f, 1.0f}, 0.52f, 3.2f, BlendMode::Additive);
        log_ = actor.display() + " transformed into Weretiger!";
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
    const bool revive = is_revive_ability(skill);
    const auto& units = battle_.combatants;
    auto target = aid ? actor.id : cmd.target_id;
    if (aid && actor.is_party && !multiple && ally_target_ < party_size_) {
        const auto& picked = units[ally_target_];
        if (!picked.merged_into_fusion && picked.alive() != revive) target = picked.id;
    }
    if (aid && (skill.flags & 0x40u) && (!actor.is_party || units[target - 1].alive() == revive)) {
        for (const auto& unit : units) {
            if (unit.is_party != actor.is_party || unit.alive() == revive || unit.merged_into_fusion) continue;
            if (!unit.is_party && opponents_[unit.id - 1 - party_size_].fled) continue;
            const auto& chosen = units[target - 1];
            if (revive || unit.max_hp - unit.hp > chosen.max_hp - chosen.hp) target = unit.id;
        }
    }
    bool used = false;
    const BattleUnit* vfx_target = nullptr;
    for (auto& unit : battle_.combatants) {
        if (unit.merged_into_fusion || unit.alive() == revive || (!both && (unit.is_party == actor.is_party) != aid) ||
            (!multiple && unit.id != target))
            continue;
        const auto* foe = unit.is_party ? nullptr : opponents_[unit.id - 1 - party_size_].record;
        Span<const u8> ranks;
        if (unit.is_party) ranks = party_resistances_[unit.id - 1];
        if (foe) ranks = opponents_[unit.id - 1 - party_size_].resistances;
        if (aid) {
            if (!unit.is_party && opponents_[unit.id - 1 - party_size_].fled) continue;
            if (support_spell(actor, unit, skill, ranks)) {
                used = true;
                if (!vfx_target) vfx_target = &unit;
            }
            continue;
        }
        if (mine_worker(foe)) {
            // The mine script lowers both HP fields immediately before Whelp Breath connects.
            if (skill.id == 120 && actor.id == 1) {
                ++impacts_;
                unit.hp = 0;
                unit.max_hp = 1;
                used = true;
                vfx_target = &unit;
            }
            continue;
        }
        const bool physical = (skill.ability_flags & 8u) != 0;
        cmd.ability_or_item_id = StrId{skill.id};
        const auto multiplier = resistance(ranks, skill.elements, physical);
        used = true;
        if (!vfx_target) vfx_target = &unit;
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
    trigger_spell_vfx(actor, vfx_target ? *vfx_target : actor, skill.id, skill.elements, aid, multiple);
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

void Combat::open_item_picker(const Session& game) {
    battle_items_.clear();
    battle_item_labels_.clear();
    battle_item_descriptions_.clear();
    battle_item_ally_.clear();
    battle_item_revive_.clear();

    std::vector<u64> ids;
    for (const auto& [proto_id, count] : game.inventory.items) {
        if (count <= 0 || proto_id == kSkillInk) continue;
        const auto* def = game.items.find(proto_id);
        const auto* rec = find_catalog_item(game, proto_id);
        const bool consumable =
            (def && def->category == ItemCategory::Consumable) || (rec && rec->category == 0u) || proto_id == kHerb;
        if (!consumable) continue;
        ids.push_back(proto_id);
    }
    std::ranges::sort(ids, [](u64 a, u64 b) {
        if (a == kHerb) return true;
        if (b == kHerb) return false;
        return a < b;
    });
    if (ids.empty()) {
        log_ = "No usable items";
        return;
    }
    for (const u64 proto_id : ids) {
        const auto* def = game.items.find(proto_id);
        const auto* rec = find_catalog_item(game, proto_id);
        const i64 count = game.inventory.items.at(proto_id);
        battle_items_.push_back(proto_id);
        battle_item_labels_.push_back(loot_name(game.items, proto_id) + "  x" + to_string(count));
        battle_item_descriptions_.push_back(rec ? rec->description : Str{});
        const bool revive = is_revive_item(rec, def);
        const bool offensive = is_offensive_item(rec, def);
        battle_item_revive_.push_back(revive);
        battle_item_ally_.push_back(!offensive);
    }
    item_cursor_ = 0u;
    log_ = "Select an item";
}

bool Combat::use_consumable(Session& game, BattleUnit& actor, u64 proto_id) {
    auto it = game.inventory.items.find(proto_id);
    if (it == game.inventory.items.end() || it->second <= 0) {
        log_ = "Out of stock";
        return false;
    }
    const auto* def = game.items.find(proto_id);
    const auto* rec = find_catalog_item(game, proto_id);
    const Str name = loot_name(game.items, proto_id);

    if (is_offensive_item(rec, def)) {
        const bool hit_all = rec && (rec->flags & 0x10u) != 0u;
        const i64 base_power = std::max<i64>(24, rec ? std::max<i64>(rec->pwr, static_cast<i64>(rec->magnitude)) : 35);
        const u32 elems = rec ? rec->elements : kElementFire;
        bool connected = false;
        const BattleUnit* vfx_target = nullptr;
        for (usize i = party_size_; i < battle_.combatants.size(); ++i) {
            auto& enemy = battle_.combatants[i];
            if (!enemy.alive() || (!hit_all && i != target_)) continue;
            const auto* foe = opponents_[i - party_size_].record;
            if (mine_worker(foe)) continue;
            const f64 mult = foe ? resistance(opponents_[i - party_size_].resistances, elems, false) : 1.0;
            const i64 dmg = std::max<i64>(1, static_cast<i64>(std::round(static_cast<f64>(base_power) * mult)));
            enemy.hp = std::max<i64>(0, enemy.hp - dmg);
            const f32 x = unit_screen_pos(enemy).x;
            std::erase_if(fx_.popups, [x](const auto& popup) { return popup.world_pos.x == x; });
            fx_.emit_damage({x, 0, 0}, dmg, false);
            ++impacts_;
            hit_shake_timer_ = 0.22f;
            connected = true;
            if (!vfx_target) vfx_target = &enemy;
            if (foe) react(enemy, elems, true, false);
        }
        if (!connected) {
            log_ = "No valid target";
            return false;
        }
        if (--it->second == 0) game.inventory.items.erase(it);
        actor.defending = false;
        attack_start_[actor.id - 1] = time_;
        trigger_spell_vfx(actor, *vfx_target, rec ? rec->id : 1u, elems, false, hit_all);
        log_ = actor.display() + " threw " + name;
        return true;
    }

    const bool revive = is_revive_item(rec, def);
    const bool all_allies = item_targets_all_allies(rec);
    const i64 ap_gain = item_ap_value(rec);
    const bool cures = item_cures_status(rec);
    const i64 hp_gain =
        (ap_gain > 0 || (cures && (!rec || rec->effect == 9u || rec->effect == 12u || rec->effect == 428u)))
            ? 0
            : item_heal_value(rec, proto_id);

    usize chosen_ally = ally_target_ < party_size_ ? ally_target_ : (actor.id - 1);
    if (revive && battle_.combatants[chosen_ally].alive()) {
        for (usize i = 0; i < party_size_; ++i) {
            if (!battle_.combatants[i].alive() && !battle_.combatants[i].merged_into_fusion) {
                chosen_ally = i;
                break;
            }
        }
    }

    bool applied = false;
    const BattleUnit* vfx_target = nullptr;
    for (usize i = 0; i < party_size_; ++i) {
        if (!all_allies && i != chosen_ally) continue;
        auto& ally = battle_.combatants[i];
        if (ally.merged_into_fusion) continue;
        if (revive) {
            if (ally.alive()) continue;
            ally.hp = std::min<i64>(ally.max_hp, std::max<i64>(1, rec && rec->magnitude ? rec->magnitude : 1));
            ally.statuses.active.clear();
            ally.berserk = false;
            applied = true;
            if (!vfx_target) vfx_target = &ally;
            continue;
        }
        if (!ally.alive()) continue;
        bool touched = false;
        if (cures && (!ally.statuses.active.empty() || ally.berserk)) {
            ally.statuses.active.clear();
            if (!ally.weretiger && ally.form_id != "kaiser_berserk"_id) ally.berserk = false;
            touched = true;
        }
        if (ap_gain > 0 && ally.ap < ally.max_ap) {
            ally.ap += std::min<i64>(ally.max_ap - ally.ap, ap_gain);
            touched = true;
        }
        if (hp_gain > 0 && ally.hp < ally.max_hp) {
            ally.hp += std::min<i64>(ally.max_hp - ally.hp, hp_gain);
            touched = true;
        }
        if (touched) {
            applied = true;
            if (!vfx_target) vfx_target = &ally;
        }
    }
    if (!applied) {
        log_ = revive ? "No fallen allies" : "No effect";
        return false;
    }
    if (--it->second == 0) game.inventory.items.erase(it);
    actor.defending = false;
    attack_start_[actor.id - 1] = time_;
    trigger_spell_vfx(actor, vfx_target ? *vfx_target : actor, rec ? rec->id : 3u, kElementHoly, true, all_allies);
    log_ = actor.display() + " used " + name;
    return true;
}

void Combat::open_equip_picker(Session& game, const BattleUnit& actor) {
    battle_gear_.clear();
    battle_gear_labels_.clear();
    battle_gear_descriptions_.clear();
    const auto member = game.roster.active[actor.id - 1];
    std::vector<u64> ids;
    for (const auto& [proto_id, count] : game.inventory.items) {
        if (count <= 0) continue;
        const auto* def = game.items.find(proto_id);
        if (!def || !gear_slot_for(game, *def) || !actor_can_equip(game, member, proto_id)) continue;
        ids.push_back(proto_id);
    }
    std::ranges::sort(ids);
    if (ids.empty()) {
        log_ = "No eligible gear to equip";
        return;
    }
    for (const u64 proto_id : ids) {
        const auto* def = game.items.find(proto_id);
        const auto* rec = find_catalog_item(game, proto_id);
        const auto diff = preview_equip_stats(game.world, member, gear_slot_for(game, *def), proto_id, game.items);
        battle_gear_.push_back(proto_id);
        battle_gear_labels_.push_back(def->id + "  P" + (diff.delta_pwr >= 0 ? "+" : "") + to_string(diff.delta_pwr) +
                                      " D" + (diff.delta_def >= 0 ? "+" : "") + to_string(diff.delta_def));
        battle_gear_descriptions_.push_back(rec ? rec->description : Str{});
    }
    action_ = Action::Equip;
    equip_cursor_ = 0u;
    log_ = "Select equipment";
}

bool Combat::equip_in_battle(Session& game, BattleUnit& actor, u64 proto_id) {
    const auto member = game.roster.active[actor.id - 1];
    const auto* def = game.items.find(proto_id);
    if (!def || !actor_can_equip(game, member, proto_id)) {
        log_ = "Cannot equip that item";
        return false;
    }
    const StrId slot = gear_slot_for(game, *def);
    if (!slot || !equip_item(game.world, member, slot, proto_id, game.inventory, game.items)) {
        log_ = "Cannot equip that item";
        return false;
    }
    char_rebuild_stats(game.world, member, game.items, game.roster.formation, actor.id - 1);
    const auto eff = compute_effective_stats(game.world, member, game.items, game.roster.formation, actor.id - 1);
    actor.max_hp = std::max<i64>(1, eff.max_hp);
    actor.hp = std::min(actor.hp, actor.max_hp);
    actor.pwr = stat(static_cast<f64>(eff.pwr));
    actor.def = stat(static_cast<f64>(eff.def));
    actor.agl = stat(static_cast<f64>(eff.agl));
    actor.intl = stat(static_cast<f64>(eff.intel));
    party_ap_rings_[actor.id - 1] = detect_ap_rings(game, member);
    log_ = actor.display() + " equipped " + def->id;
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
    auto& state = opponents_[enemy.id - 1 - party_size_];
    const auto* foe = state.record;
    if (mine_worker(foe) && enemy.pwr == 0) return;
    auto& units = battle_.combatants;

    // Bias enemy targeting toward front-row tanks using active formation weights.
    f64 total_weight = 0.0;
    for (usize i = 0; i < party_size_; ++i) {
        if (units[i].alive())
            total_weight += std::max(0.01, formation_target_weight(game.roster.formation, i, party_size_));
    }
    usize index = 0;
    if (total_weight > 0.0) {
        f64 roll = static_cast<f64>(battle_.rng.ai().next_f32()) * total_weight;
        for (usize i = 0; i < party_size_; ++i) {
            if (!units[i].alive()) continue;
            const f64 w = std::max(0.01, formation_target_weight(game.roster.formation, i, party_size_));
            index = i;
            if (roll < w) break;
            roll -= w;
        }
    } else {
        while (index < party_size_ && !units[index].alive()) ++index;
    }
    if (index >= party_size_ || !units[index].alive()) return;

    BattleCommand cmd{BattleCommandKind::Attack, enemy.id, units[index].id, {}, {}, 0};
    if (state.overlay && !state.overlay_phase_fired &&
        static_cast<f64>(enemy.hp) * 100.0 <= static_cast<f64>(enemy.max_hp) * state.overlay->hp_phase_pct) {
        state.overlay_phase_fired = true;
        ++reactions_;
        enemy.pwr = stat(enemy.pwr * 1.12);
        trigger_spell_vfx(enemy, units[index], state.overlay->id, kElementFire, false, true);
        log_ = enemy.name + " enters Phase 2!";
        if (state.tactics && !state.tactics->skills.empty()) {
            const auto* sig = ability(StrId{state.tactics->skills.front()});
            if (sig && sig->id && cast(game, cmd, *sig)) return;
        }
        if (!enemy.known_skills.empty()) {
            const auto* sig = ability(enemy.known_skills.front());
            if (sig && sig->id && cast(game, cmd, *sig)) return;
        }
    }
    if (foe) {
        react(enemy);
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
        if (spell != training_spells_.spells.end() && enemy.ap >= spell->ap_cost) {
            cmd.kind = BattleCommandKind::Ability;
            trigger_spell_vfx(enemy, units[index], static_cast<u32>(spell - training_spells_.spells.begin()) + 1u,
                              kElementFire, false, spell->targets_all);
        }
    }
    hit(game, cmd);
}

namespace {

const SpellEffectDef& ability_for(const SpellEffectGraph& graph, const BattleUnit& actor) {
    return *graph.find(std::ranges::contains(actor.known_skills, venom) ? "bmagic011" : "bmagic001");
}

DragonFormResult transform(Session& game, BattleSession& battle, BattleUnit& actor, const std::vector<Str>& genes,
                           const std::vector<usize>& selection, std::vector<usize>& merged_allies) {
    std::vector<StrView> chosen;
    chosen.reserve(selection.size());
    for (usize index : selection) chosen.emplace_back(genes[index]);
    std::array<StrView, 2> allies{};
    std::array<usize, 2> ally_indices{};
    usize living = 0;
    for (usize i = 0; i < battle.combatants.size(); ++i) {
        const auto& member = battle.combatants[i];
        if (!member.is_party || !member.alive() || member.id == actor.id) continue;
        allies[living] = member.name;
        ally_indices[living] = i;
        ++living;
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

    // Fusion hybrids absorb both living allies, pooling their HP and PWR until Revert or battle end.
    const bool is_fusion = form.form_id == "hybrid" || form.splice_id.starts_with("hybrid_");
    if (is_fusion && living == allies.size()) {
        for (const usize idx : ally_indices) {
            auto& ally = battle.combatants[idx];
            actor.max_hp += std::max<i64>(1, ally.max_hp / 2);
            actor.hp = actor.max_hp;
            actor.pwr = stat(static_cast<f64>(actor.pwr) + static_cast<f64>(ally.pwr) * 0.30);
            ally.merged_into_fusion = true;
            merged_allies.push_back(idx);
        }
    }
    if (form.form_id == "kaiser_berserk") {
        actor.berserk = true;
        actor.statuses.apply("status.berserk"_id, 99u, 1);
    }
    return form;
}

} // namespace

bool Combat::player_turn(Session& game, BattleUnit& actor) {
    auto& enemy = battle_.combatants[target_];
    BattleCommand cmd{BattleCommandKind::Attack, actor.id, enemy.id, {}, {}, 0};
    if (equip_cursor_) {
        const u64 proto_id = battle_gear_[*equip_cursor_];
        equip_cursor_.reset();
        action_ = Action::Attack;
        (void)equip_in_battle(game, actor, proto_id);
        return false;
    }
    if (item_cursor_) {
        const u64 proto_id = battle_items_[*item_cursor_];
        item_cursor_.reset();
        return use_consumable(game, actor, proto_id);
    }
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
        trigger_spell_vfx(actor, enemy, StrId{spell.id} == venom ? 11u : 1u,
                          StrId{spell.id} == venom ? kElementStatus : kElementFire, false, spell.targets_all);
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
        if (!training_ && game.area.area_id != "dev_gym" && !(game.grid && game.grid->is_mod_area) &&
            actor.name != "Ryu") {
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
                const auto gene_limit =
                    static_cast<usize>(std::max<i64>(1, evaluate_cap_rule(game.world, "bof3.gene_limit"_id, 3)));
                if (selected_genes_.size() >= gene_limit) {
                    log_ = "Select up to " + to_string(gene_limit) + " genes";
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
        const BattleUnit pre_form = actor;
        const auto pre_ranks = ranks;
        std::vector<usize> merged_allies;
        const auto form = transform(game, battle_, actor, available_genes_, selected_genes_, merged_allies);
        if (!training_) {
            const auto member = game.roster.active[actor.id - 1];
            game.world.registry().emplace_or_replace<DragonTemplate>(member, pre_form, pre_ranks, (cost + 1) / 2,
                                                                     std::move(merged_allies));
        }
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
        trigger_spell_vfx(actor, actor, 100u, kElementHoly, true, false);
        queue_flash({0.48f, 0.96f, 0.90f, 1.0f}, 0.55f, 3.0f, BlendMode::Additive);
        selected_genes_.clear();
        gene_cursor_.reset();
        return true;
    }
    case Action::Herb: {
        auto it = game.inventory.items.find(kHerb);
        auto& recipient = (ally_target_ < party_size_ && battle_.combatants[ally_target_].alive())
                              ? battle_.combatants[ally_target_]
                              : actor;
        if (it == game.inventory.items.end() || it->second <= 0 || recipient.hp == recipient.max_hp) {
            log_ = recipient.hp == recipient.max_hp ? "Already at full HP" : "No Herbs left";
            return false;
        }
        if (--it->second == 0) game.inventory.items.erase(it);
        const auto* herb = find_catalog_item(game, kHerb);
        if (herb && herb->magnitude) {
            recipient.hp += std::min<i64>(recipient.max_hp - recipient.hp, herb->magnitude);
            log_ = actor.display() + " used " + herb->name;
            actor.defending = false;
            trigger_spell_vfx(actor, recipient, herb->id, kElementHoly, true, false);
            return true;
        }
        cmd.kind = BattleCommandKind::Item;
        cmd.target_id = recipient.id;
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
    case Action::Equip:
        open_equip_picker(game, actor);
        return false;
    }
    return battle_.execute_command(cmd).executed;
}

bool Combat::update(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    time_ += dt;
    fx_.step(dt);
    hit_shake_timer_ = std::max(0.0f, hit_shake_timer_ - dt);
    for (auto& vfx : active_vfx_) vfx.timer += dt;
    std::erase_if(active_vfx_, [](const ActiveSpellVfx& vfx) { return vfx.timer >= vfx.duration; });
    if (!battle_.active) return (pressed & (HostInputConfirm | HostInputCancel)) != 0;
    auto& actor = battle_.combatants[turns_[turn_].combatant_id - 1];
    if (pressed & HostInputCancel) {
        if (!gene_cursor_ && !skill_cursor_ && !item_cursor_ && !equip_cursor_) action_ = Action::Escape;
        if (equip_cursor_) action_ = Action::Attack;
        skill_cursor_.reset();
        gene_cursor_.reset();
        item_cursor_.reset();
        equip_cursor_.reset();
        selected_genes_.clear();
        return false;
    }
    const bool in_sub = gene_cursor_ || skill_cursor_ || item_cursor_ || equip_cursor_;
    if (!in_sub) {
        if (action_ == Action::Herb && (pressed & (HostInputAction | HostInputNext | HostInputAuxNorth)) != 0u) {
            open_item_picker(game);
            return false;
        }
        if ((pressed & (HostInputMenu | HostInputAuxWest)) != 0u ||
            (action_ != Action::Herb && (pressed & HostInputNext) != 0u)) {
            open_equip_picker(game, actor);
            return false;
        }
    }
    if (pressed & (HostInputUp | HostInputDown)) {
        const bool previous = (pressed & HostInputUp) != 0;
        if (gene_cursor_)
            *gene_cursor_ = cycle(*gene_cursor_, available_genes_.size() + 1, previous);
        else if (skill_cursor_)
            *skill_cursor_ = cycle(*skill_cursor_, actor.known_skills.size(), previous);
        else if (item_cursor_)
            *item_cursor_ = cycle(*item_cursor_, battle_items_.size(), previous);
        else if (equip_cursor_)
            *equip_cursor_ = cycle(*equip_cursor_, battle_gear_.size(), previous);
        else
            action_ = static_cast<Action>(cycle(static_cast<usize>(action_), kPrimaryActionCount, previous));
    }
    if (!gene_cursor_ && !equip_cursor_ && (pressed & (HostInputLeft | HostInputRight))) {
        const bool previous = (pressed & HostInputLeft) != 0;
        if (targeting_ally(game, actor))
            select_ally(previous, targeting_dead_ally(game, actor));
        else
            select_target(previous);
    }
    if (!(pressed & HostInputConfirm)) return false;
    if (player_turn(game, actor)) {
        tick_actor_turn_end(actor);
        ++turn_;
        action_ = Action::Attack;
        advance(game);
    }
    // Keep the result visible until the player acknowledges it.
    return false;
}

namespace {

constexpr Vec4 gold{1, .78f, .35f, 1};
constexpr Vec4 ivory{1, .95f, .8f, 1};
constexpr Vec4 jade{.43f, .91f, .8f, 1};
constexpr Vec4 crimson{.94f, .26f, .26f, 1};
constexpr Vec4 hp_green{.30f, .88f, .46f, 1};
constexpr Vec4 hp_amber{.96f, .76f, .24f, 1};
constexpr Vec4 ap_cyan{.34f, .76f, .98f, 1};
constexpr Vec4 royal_sel{.22f, .44f, .76f, .46f};
constexpr Vec4 active_card_tint{.20f, .46f, .78f, .32f};
constexpr Vec4 ally_card_tint{.62f, .52f, .18f, .34f};

f32 fit_battle_text(f32 desired, f32 aspect, f32 width_budget, usize chars) {
    const f32 limit = aspect * width_budget / (0.68f * static_cast<f32>(std::max<usize>(1u, chars)));
    return std::min(desired, limit);
}

Vec4 battle_hp_color(f32 ratio) noexcept {
    if (ratio < 0.25f) return crimson;
    if (ratio < 0.50f) return hp_amber;
    return hp_green;
}

bool has_sprite_slot(Span<const RenderImage> sprites, usize slot) {
    return slot < sprites.size() && sprites[slot].width > 0u && sprites[slot].height > 0u &&
           !sprites[slot].rgba.empty();
}

usize pick_available_slot(Span<const RenderImage> sprites, usize preferred, usize fallback) {
    if (has_sprite_slot(sprites, preferred)) return preferred;
    return fallback;
}

usize party_pose(Span<const RenderImage> sprites, const BattleUnit& unit, StrView splice_id, bool pajamas) {
    if (unit.weretiger || unit.form_id == "weretiger"_id) {
        return pick_available_slot(sprites, 54u, 29u);
    }
    if (!unit.form_id) {
        if (unit.name == "Ryu" && pajamas) return pick_available_slot(sprites, 50u, 27u);
        if (unit.name == "Ryu" && unit.adult_form) return pick_available_slot(sprites, 51u, 27u);
        if (unit.name == "Nina" && unit.adult_form) return pick_available_slot(sprites, 52u, 28u);
        const auto actor = actor_index(unit.name, 7);
        if (actor < 7) return 27u + actor;
        return std::numeric_limits<usize>::max();
    }
    if (unit.form_id == "kaiser_controlled"_id || unit.form_id == "kaiser_berserk"_id ||
        unit.form_id == "kaiser_failure"_id || unit.form_id == "kaiser"_id) {
        return pick_available_slot(sprites, 53u, 27u);
    }
    if (!splice_id.empty()) {
        const auto slot = dragon_sprite_slot(splice_id, splice_id);
        if (slot != std::numeric_limits<usize>::max()) {
            if (slot == 53u) return pick_available_slot(sprites, 53u, 27u);
            if (slot == 54u) return pick_available_slot(sprites, 54u, 29u);
            if (slot >= 55u && slot <= 63u) return pick_available_slot(sprites, slot, slot - 21u);
            return slot;
        }
    }
    if (unit.form_id == "whelp"_id || unit.form_id == "flame_whelp"_id || unit.form_id == "radiance_whelp"_id ||
        unit.form_id == "shadow_whelp"_id || unit.form_id == "whelp_failure"_id || unit.form_id == "wildfire"_id)
        return 46u;
    if (unit.form_id == "frost_whelp"_id) return pick_available_slot(sprites, 55u, 46u);
    if (unit.form_id == "thunder_whelp"_id) return pick_available_slot(sprites, 56u, 46u);
    if (unit.form_id == "trygon"_id) return pick_available_slot(sprites, 55u, 34u);
    if (unit.form_id == "mammoth"_id) return pick_available_slot(sprites, 61u, 40u);
    if (unit.form_id == "myrmidon"_id) return pick_available_slot(sprites, 62u, 41u);
    if (unit.form_id == "dragon"_id) return 34u;
    if (unit.form_id == "pygmy"_id) return 35u;
    if (unit.form_id == "tiamat"_id) return 38u;
    if (unit.form_id == "behemoth"_id) return 40u;
    if (unit.form_id == "warrior"_id) return 41u;
    if (unit.form_id == "hybrid"_id) return 37u;
    return std::numeric_limits<usize>::max();
}

const RenderImage* battle_pose(Span<const RenderImage> images, Span<const BattleAnimation> animations, usize index,
                               f32 time, f32 attack_start) {
    if (index < animations.size()) {
        const auto& clips = animations[index];
        const auto tick = static_cast<u32>(std::max(0.0f, time - attack_start) * 60);
        if (attack_start >= 0 && tick < clips.attack.duration()) return clips.attack.sample(tick);
        if (const auto* idle = clips.idle.sample_at(time, 60.0f)) return idle;
    }
    if (index >= images.size()) return nullptr;
    const auto& image = images[index];
    return image.width && image.height && !image.rgba.empty() ? &image : nullptr;
}

} // namespace

usize Combat::draw_side(RenderFrameOutput& frame, Span<const BattleUnit> side, u32 focus, f32 aspect,
                        f32 shake_x) const {
    usize drawn = 0;
    const auto count = static_cast<f32>(std::max<usize>(1u, side.size()));
    for (usize i = 0; i < side.size(); ++i) {
        const auto& unit = side[i];
        if (!unit.alive()) continue;
        const f32 t = (static_cast<f32>(i) + .5f) / count;
        const f32 x = position_x(unit.is_party, t) + shake_x;
        const f32 y = .615f - .1f * t;
        const auto* source = unit.is_party ? nullptr : opponents_[i].record;
        const auto started = attack_start_[unit.id - 1];
        const RenderImage* sprite = nullptr;
        if (unit.is_party) {
            const bool pajamas = i < party_pajamas_.size() && party_pajamas_[i];
            const StrView splice = i < party_splices_.size() ? StrView{party_splices_[i]} : StrView{};
            const usize slot = party_pose(frame.sprites, unit, splice, pajamas);
            sprite = battle_pose(frame.sprites, party_animations_, slot, time_, started);
        } else if (source) {
            sprite = battle_pose(enemy_art_, enemy_animations_, source->sprite_id, time_, started);
        }
        const bool boss = !unit.is_party && (!phases_.empty() || (source && source->boss));
        const f32 max_width = .36f / count;
        const f32 ratio = sprite ? static_cast<f32>(sprite->width) / static_cast<f32>(sprite->height) : .8f;
        f32 ideal_height = boss ? .285f : .158f;
        if (sprite && unit.is_party) {
            const u32 max_clamp = unit.form_id ? 128u : 72u;
            ideal_height *= static_cast<f32>(std::clamp(sprite->height, 32u, max_clamp)) / 52.0f;
        }
        const f32 height = std::min(ideal_height, max_width * aspect / ratio);
        const f32 w = height * .37f / aspect;
        rect(frame, x - w, y - .005f, 2 * w, .011f, {.09f, .18f, .17f, .71f}, 5);
        if (sprite) {
            // The battle catalog stores poses facing right.
            draw_sprite(frame, *sprite, {x, y}, height, aspect, !unit.is_party, 7);
            ++drawn;
        }
        if (unit.id == focus) {
            draw_cursor_art(frame, menu_art_, aspect, x - .03f / aspect, y - height - .045f, .034f, 8);
        }
    }
    return drawn;
}

void Combat::draw_vfx(RenderFrameOutput& frame, f32 aspect) const {
    for (const auto& vfx : active_vfx_) {
        const f32 p = std::clamp(vfx.timer / std::max(0.05f, vfx.duration), 0.0f, 1.0f);
        const f32 fade = (1.0f - p) * vfx.color.a;
        Vec4 core = vfx.color;
        core.a = fade;
        const Vec2 delta = vfx.target_pos - vfx.caster_pos;
        const f32 len = std::max(0.001f, std::hypot(delta.x, delta.y));
        const Vec2 perp{-delta.y / len * 0.018f * (1.0f - 0.5f * p), delta.x / len * 0.018f * (1.0f - 0.5f * p)};
        const Vec2 tip = vfx.caster_pos + delta * std::min(1.0f, p * 2.2f);
        frame.triangles.push_back(
            {vfx.caster_pos + perp, vfx.caster_pos - perp, tip, core, 9u, 0u, {}, {}, {}, vfx.blend});

        const Vec2 center = vfx.targets_all ? Vec2{vfx.target_pos.x < 0.5f ? 0.25f : 0.75f, 0.48f} : vfx.target_pos;
        const f32 spread = vfx.targets_all ? 0.16f : 0.075f;
        for (u32 ring = 0; ring < vfx.ring_count; ++ring) {
            const f32 r = spread * (0.28f + p * 0.95f) * (1.0f + 0.22f * static_cast<f32>(ring));
            const f32 rx = r / std::max(0.5f, aspect);
            Vec4 ring_col = core;
            ring_col.a = fade * (0.78f - 0.16f * static_cast<f32>(ring));
            const Vec2 n{center.x, center.y - r};
            const Vec2 s{center.x, center.y + r};
            const Vec2 e{center.x + rx, center.y};
            const Vec2 w{center.x - rx, center.y};
            frame.triangles.push_back({n, e, center, ring_col, 9u, 0u, {}, {}, {}, vfx.blend});
            frame.triangles.push_back({e, s, center, ring_col, 9u, 0u, {}, {}, {}, vfx.blend});
            frame.triangles.push_back({s, w, center, ring_col, 9u, 0u, {}, {}, {}, vfx.blend});
            frame.triangles.push_back({w, n, center, ring_col, 9u, 0u, {}, {}, {}, vfx.blend});
        }
        Vec4 glow = core;
        glow.a = fade * 0.35f;
        frame.quads.push_back({center.x - spread / aspect, center.y - spread * 0.6f, (spread * 2.0f) / aspect,
                               spread * 1.2f, glow, 0.0f, 9u, vfx.blend});
    }
}

void Combat::draw_status_badges(RenderFrameOutput& frame, const BattleUnit& unit, f32 x, f32 y, f32 scale) {
    struct Badge {
        StrView tag;
        Vec4 bg;
    };
    std::array<Badge, 5> badges{};
    usize count = 0;
    const auto push = [&](StrView tag, Vec4 bg) {
        if (count < badges.size()) badges[count++] = {tag, bg};
    };
    if (unit.statuses.has("status.poison"_id)) push("PSN", {0.52f, 0.20f, 0.72f, 0.92f});
    if (unit.statuses.has("status.blind"_id)) push("BLD", {0.28f, 0.36f, 0.56f, 0.92f});
    if (unit.statuses.has("status.confused"_id)) push("CNF", {0.78f, 0.24f, 0.58f, 0.92f});
    if (unit.statuses.has("status.sleep"_id)) push("SLP", {0.20f, 0.52f, 0.78f, 0.92f});
    if (unit.statuses.has("status.egg"_id)) push("EGG", {0.76f, 0.64f, 0.16f, 0.92f});
    if (unit.berserk || unit.statuses.has("status.berserk"_id)) push("BSK", {0.78f, 0.16f, 0.16f, 0.92f});
    if (unit.statuses.has("status.shield"_id) || unit.statuses.has("status.barrier"_id))
        push("SHD", {0.18f, 0.62f, 0.42f, 0.92f});
    if (unit.statuses.has("status.might"_id)) push("MGT", {0.78f, 0.42f, 0.14f, 0.92f});
    if (unit.statuses.has("status.speed_up"_id)) push("SPD", {0.18f, 0.64f, 0.68f, 0.92f});
    if (unit.statuses.has("status.silence"_id)) push("SIL", {0.42f, 0.44f, 0.50f, 0.92f});

    for (usize i = 0; i < count; ++i) {
        const f32 bx = x + static_cast<f32>(i) * 0.039f;
        rect(frame, bx, y, 0.036f, 0.023f, badges[i].bg, 15u);
        label(frame, bx + 0.003f, y + 0.002f, 0.017f * scale, badges[i].tag, ivory, 21u);
    }
}

void Combat::draw_commands(RenderFrameOutput& frame, const BattleUnit& actor, f32 scale, f32 aspect) const {
    // Floating top-left target nameplate and HP gauge window.
    const auto& target = battle_.combatants[target_];
    draw_window_art(frame, menu_art_, aspect, 0.018f, 0.022f, 0.305f, 0.115f, 10u, false);
    label(frame, 0.030f, 0.030f, fit_battle_text(0.032f * scale, aspect, 0.280f, target.name.size()), target.name,
          ivory);
    label(frame, 0.030f, 0.070f, 0.024f * scale, to_string(target.hp) + " / " + to_string(target.max_hp) + " HP", gold);
    const f32 target_ratio = target.max_hp > 0
                                 ? std::clamp(static_cast<f32>(target.hp) / static_cast<f32>(target.max_hp), 0.0f, 1.0f)
                                 : 0.0f;
    draw_gauge(frame, 0.030f, 0.106f, 0.280f, 0.015f, target_ratio, battle_hp_color(target_ratio), 14u);
    draw_status_badges(frame, target, 0.018f, 0.145f, scale);

    // Floating bottom-left two-column battle command window with retail icons and pointing-hand cursor.
    draw_window_art(frame, menu_art_, aspect, 0.015f, 0.685f, 0.445f, 0.290f, 10u, false);
    const usize cursor = gene_cursor_.value_or(
        skill_cursor_.value_or(item_cursor_.value_or(equip_cursor_.value_or(static_cast<usize>(action_)))));
    usize count = kPrimaryActionCount;
    if (gene_cursor_) count = available_genes_.size() + 1;
    if (skill_cursor_) count = actor.known_skills.size();
    if (item_cursor_) count = battle_items_.size();
    if (equip_cursor_) count = battle_gear_.size();
    const usize page = kPrimaryActionCount;
    const usize first = cursor / page * page;
    const f32 cur_h = 0.032f * scale;
    const f32 cursor_adv = (2.0f * cur_h) / aspect + 0.005f;
    for (usize i = first; i < std::min(first + page, count); ++i) {
        const f32 col_x = (i - first < 4) ? 0.028f : 0.244f;
        const f32 col_w = 0.204f;
        const f32 y = 0.700f + static_cast<f32>(i % 4) * 0.066f;
        const f32 row_h = 0.056f;
        if (i == cursor) {
            rect(frame, col_x, y, col_w, row_h, royal_sel, 12u);
            draw_cursor_art(frame, menu_art_, aspect, col_x + 0.002f, y + (row_h - cur_h) * 0.5f, cur_h, 16u);
        }
        Str title;
        if (gene_cursor_) {
            title = i == available_genes_.size() ? "Fuse" : gene_titles_[i];
            if (std::ranges::contains(selected_genes_, i)) title.insert(0, "+ ");
        } else if (skill_cursor_) {
            if (const auto* skill = ability(actor.known_skills[i])) {
                u32 cost = skill->cost;
                if (actor.is_party && actor.id >= 1u && actor.id - 1u < party_ap_rings_.size()) {
                    const auto [spirit, shaman] = party_ap_rings_[actor.id - 1u];
                    cost = ability_ap_cost(skill->cost, spirit, shaman);
                }
                title = skill->name + "  " + to_string(cost) + " AP";
            }
        } else if (item_cursor_) {
            title = battle_item_labels_[i];
        } else if (equip_cursor_) {
            title = battle_gear_labels_[i];
        } else if (i == static_cast<usize>(Action::Ability) && training_) {
            const auto& spell = ability_for(training_spells_, actor);
            title = StrId{spell.id} == venom ? "Venom" : "Flare";
            title += "   " + to_string(spell.ap_cost) + " AP";
        } else {
            title = actions[i];
        }
        f32 left = col_x + cursor_adv;
        if (!menu_art_.empty() && !gene_cursor_ && !skill_cursor_ && !item_cursor_ && !equip_cursor_) {
            constexpr auto icons = std::to_array<u32>({0, 1, 3, 1, 1, 2, 4, 6});
            const f32 icon_h = 0.038f * scale;
            draw_command(frame, menu_art_, aspect, icons[i], i == cursor, left, y + (row_h - icon_h) * 0.5f, icon_h);
            left += 0.044f * scale / aspect;
        }
        const f32 text_budget = std::max(0.05f, col_x + col_w - 0.006f - left);
        const f32 text_h = fit_battle_text(0.027f * scale, aspect, text_budget, title.size());
        label(frame, left, y + (row_h - text_h) * 0.44f, text_h, title, i == cursor ? gold : ivory);
    }

    // Bottom-right floating party status cards with retail portraits and HP/AP gauges.
    const usize current = actor.id - 1;
    const usize begin = current / 4 * 4;
    const usize shown = party_size_ > begin ? std::min<usize>(party_size_ - begin, 4u) : 0u;
    if (shown == 0u) return;
    const f32 gap = shown == 4u ? 0.006f : 0.009f;
    const f32 card_w = shown == 4u ? (0.510f - 3.0f * gap) * 0.25f : 0.164f;
    const f32 total_w = static_cast<f32>(shown) * card_w + static_cast<f32>(shown - 1u) * gap;
    const f32 start_x = 0.985f - total_w;
    constexpr f32 card_y = 0.765f;
    constexpr f32 card_h = 0.210f;
    for (usize slot = 0; slot < shown; ++slot) {
        const usize i = begin + slot;
        const auto& member = battle_.combatants[i];
        const f32 cx = start_x + static_cast<f32>(slot) * (card_w + gap);
        const bool is_ally_focus = (item_cursor_ || skill_cursor_ || action_ == Action::Herb) && i == ally_target_;
        draw_window_art(frame, menu_art_, aspect, cx, card_y, card_w, card_h, 10u, false);
        if (i == current) {
            rect(frame, cx + 0.002f, card_y + 0.002f, card_w - 0.004f, card_h - 0.004f, active_card_tint, 11u);
        } else if (is_ally_focus) {
            rect(frame, cx + 0.002f, card_y + 0.002f, card_w - 0.004f, card_h - 0.004f, ally_card_tint, 11u);
        }
        f32 name_x = cx + 0.008f;
        const u32 actor_idx = actor_index(member.name, 7u);
        if (!menu_art_.empty() && actor_idx < 7u) {
            constexpr f32 portrait_h = 0.072f;
            draw_portrait_art(frame, menu_art_, aspect, actor_idx, cx + 0.007f, card_y + 0.010f, portrait_h, 15u);
            name_x = cx + 0.011f + portrait_h * (40.0f / 48.0f) / aspect;
        }
        Vec4 ink = ivory;
        if (!member.alive())
            ink = crimson;
        else if (i == current)
            ink = jade;
        else if (is_ally_focus)
            ink = gold;
        const Str display = member.merged_into_fusion ? member.display() + " (Fused)" : member.display();
        const f32 name_budget = std::max(0.03f, cx + card_w - 0.006f - name_x);
        label(frame, name_x, card_y + 0.011f, fit_battle_text(0.024f * scale, aspect, name_budget, display.size()),
              display, ink);
        draw_status_badges(frame, member, name_x, card_y + 0.046f, scale);

        const f32 hp_ratio = member.max_hp > 0
                                 ? std::clamp(static_cast<f32>(member.hp) / static_cast<f32>(member.max_hp), 0.0f, 1.0f)
                                 : 0.0f;
        const f32 ap_ratio = member.max_ap > 0
                                 ? std::clamp(static_cast<f32>(member.ap) / static_cast<f32>(member.max_ap), 0.0f, 1.0f)
                                 : 0.0f;
        const Str hp_text =
            shown == 4u ? "HP " + to_string(member.hp) : "HP " + to_string(member.hp) + "/" + to_string(member.max_hp);
        const Str ap_text =
            shown == 4u ? "AP " + to_string(member.ap) : "AP " + to_string(member.ap) + "/" + to_string(member.max_ap);
        label(frame, cx + 0.008f, card_y + 0.092f,
              fit_battle_text(0.021f * scale, aspect, card_w - 0.016f, hp_text.size()), hp_text,
              member.alive() ? ivory : crimson);
        draw_gauge(frame, cx + 0.008f, card_y + 0.121f, card_w - 0.016f, 0.013f, hp_ratio, battle_hp_color(hp_ratio),
                   14u);
        label(frame, cx + 0.008f, card_y + 0.143f,
              fit_battle_text(0.021f * scale, aspect, card_w - 0.016f, ap_text.size()), ap_text, jade);
        draw_gauge(frame, cx + 0.008f, card_y + 0.172f, card_w - 0.016f, 0.013f, ap_ratio, ap_cyan, 14u);
    }
}

void Combat::draw_results(RenderFrameOutput& frame, f32 scale, f32 aspect) const {
    if (rewards_.game_over) {
        rect(frame, 0.0f, 0.0f, 1.0f, 1.0f, {0.32f, 0.03f, 0.05f, 0.56f}, 11u);
        draw_window_art(frame, menu_art_, aspect, 0.22f, 0.26f, 0.56f, 0.36f, 12u, true);
        label(frame, 0.35f, 0.32f, 0.068f * scale, "GAME OVER", crimson, 22u);
        label(frame, 0.31f, 0.44f, 0.030f * scale, "The party has fallen in battle.", ivory, 22u);
        label(frame, 0.30f, 0.53f, 0.028f * scale, "Confirm to return to Title", gold, 22u);
        return;
    }
    if (!rewards_.victory) {
        draw_window_art(frame, menu_art_, aspect, 0.16f, 0.70f, 0.68f, 0.22f, 10u, true);
        label(frame, 0.20f, 0.74f, 0.036f * scale, log_, gold, 22u);
        label(frame, 0.20f, 0.84f, 0.030f * scale, "Confirm to continue", ivory, 22u);
        return;
    }

    // Floating top victory banner and bottom EXP / Level-Up windows leaving the 3D arena visible.
    draw_window_art(frame, menu_art_, aspect, 0.02f, 0.02f, 0.96f, 0.135f, 10u, true);
    label(frame, 0.042f, 0.030f, 0.046f * scale, "VICTORY", gold, 22u);
    label(frame, 0.780f, 0.034f, 0.028f * scale, "ROUND   " + to_string(battle_.round_number), jade, 22u);
    label(frame, 0.042f, 0.095f, 0.028f * scale,
          "+" + to_string(rewards_.total_exp) + " EXP    +" + to_string(rewards_.total_zenny) + " Zenny", jade, 22u);
    if (!rewards_.dropped_item_names.empty()) {
        Str loot = "Spoils: ";
        for (usize i = 0; i < rewards_.dropped_item_names.size(); ++i) {
            if (i) loot += ", ";
            loot += rewards_.dropped_item_names[i];
        }
        label(frame, 0.415f, 0.095f, fit_battle_text(0.026f * scale, aspect, 0.54f, loot.size()), loot, ivory, 22u);
    }

    // Bottom-left party EXP progress window.
    draw_window_art(frame, menu_art_, aspect, 0.02f, 0.66f, 0.48f, 0.31f, 10u, true);
    const usize shown_members = std::min<usize>(exp_snapshots_.size(), 4u);
    for (usize i = 0; i < shown_members; ++i) {
        const auto& snap = exp_snapshots_[i];
        const f32 y = 0.682f + static_cast<f32>(i) * 0.068f;
        label(frame, 0.040f, y, 0.025f * scale, snap.name + "  Lv " + to_string(snap.level),
              snap.alive ? ivory : crimson, 22u);
        draw_gauge(frame, 0.215f, y + 0.008f, 0.155f, 0.015f, std::clamp(snap.exp.ratio, 0.0f, 1.0f), jade, 14u);
        label(frame, 0.380f, y + 0.002f, 0.020f * scale,
              to_string(snap.exp.current_exp) + "/" + to_string(snap.exp.next_level_exp), gold, 22u);
    }

    // Bottom-right Level-Up stat gain window.
    draw_window_art(frame, menu_art_, aspect, 0.52f, 0.66f, 0.46f, 0.31f, 10u, true);
    if (!rewards_.level_ups.empty()) {
        label(frame, 0.542f, 0.678f, 0.028f * scale, "LEVEL UP!", gold, 22u);
        const usize shown_lu = std::min<usize>(rewards_.level_ups.size(), 3u);
        for (usize i = 0; i < shown_lu; ++i) {
            const auto& lu = rewards_.level_ups[i];
            const f32 y = 0.718f + static_cast<f32>(i) * 0.068f;
            const Str header = lu.name + "  Lv " + to_string(lu.old_level) + "->" + to_string(lu.new_level) + "  +HP " +
                               to_string(lu.d_hp) + " +AP " + to_string(lu.d_ap);
            label(frame, 0.542f, y, fit_battle_text(0.023f * scale, aspect, 0.42f, header.size()), header, jade, 22u);
            Str gains = "+PWR " + to_string(lu.d_pwr) + " +DEF " + to_string(lu.d_def) + " +AGL " +
                        to_string(lu.d_agl) + " +INT " + to_string(lu.d_int);
            if (!lu.learned_skills.empty()) {
                gains += "   Learned: ";
                for (usize j = 0; j < lu.learned_skills.size(); ++j) {
                    if (j) gains += ", ";
                    gains += lu.learned_skills[j];
                }
            }
            label(frame, 0.542f, y + 0.030f, fit_battle_text(0.020f * scale, aspect, 0.42f, gains.size()), gains, ivory,
                  22u);
        }
    } else {
        label(frame, 0.542f, 0.720f, fit_battle_text(0.027f * scale, aspect, 0.42f, log_.size()), log_, ivory, 22u);
    }
    label(frame, 0.542f, 0.925f, 0.024f * scale, "Confirm to continue", gold, 22u);
}

void Combat::draw(RenderFrameOutput& frame, f32 aspect) const {
    const f32 scale = std::clamp(aspect * .75f, .26f, 1.0f);
    const f32 shake_x = hit_shake_timer_ > 0.0f ? std::sin(time_ * 95.0f) * 0.012f * (hit_shake_timer_ / 0.22f) : 0.0f;
    frame.status_banner = log_;
    const auto units = Span<const BattleUnit>{battle_.combatants};
    const u32 active = battle_.active ? turns_[turn_].combatant_id : 0;
    bool show_ally_cursor = false;
    if (battle_.active && ally_target_ < party_size_) {
        if (item_cursor_ && *item_cursor_ < battle_item_ally_.size()) {
            show_ally_cursor = battle_item_ally_[*item_cursor_];
        } else if (skill_cursor_ && active > 0u && *skill_cursor_ < units[active - 1].known_skills.size()) {
            const auto* sk = ability(units[active - 1].known_skills[*skill_cursor_]);
            show_ally_cursor = sk && is_ally_ability(*sk);
        } else if (action_ == Action::Herb && !gene_cursor_ && !equip_cursor_) {
            show_ally_cursor = true;
        }
    }
    const u32 party_focus = show_ally_cursor ? units[ally_target_].id : active;
    const auto heroes = draw_side(frame, units.first(party_size_), party_focus, aspect, shake_x);
    frame.counters.emplace_back("party_art", heroes);
    const auto drawn =
        draw_side(frame, units.subspan(party_size_), battle_.active ? units[target_].id : 0, aspect, shake_x);
    const auto* foe = battle_.active ? opponents_[target_ - party_size_].record : nullptr;
    frame.counters.emplace_back("enemy", foe ? foe->id : 0);
    frame.counters.emplace_back("enemy_art", drawn);
    frame.counters.emplace_back("bosses", bosses.bosses.size());
    frame.counters.emplace_back("boss_overlays", boss_overlays_.size());
    frame.counters.emplace_back("spell_fx", spell_fx_count_);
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
    draw_vfx(frame, aspect);
    for (const auto& popup : fx_.popups) {
        label(frame, popup.world_pos.x, .34f - popup.world_pos.y * .11f, .065f * scale, to_string(-popup.value),
              popup.critical ? gold : ivory);
    }
    const auto& flash = fx_.flash;
    if (flash.intensity > 0)
        frame.quads.push_back(
            {0, 0, 1, 1.0f, {flash.r, flash.g, flash.b, flash.intensity}, 0.0f, 9u, BlendMode::Additive});
    if (!battle_.active) {
        draw_results(frame, scale, aspect);
        return;
    }
    const auto& actor = units[active - 1];
    frame.counters.emplace_back("actor_id", actor_index(actor.name, 7));

    // Compact top-right round, turn, and live action announcement banner.
    draw_window_art(frame, menu_art_, aspect, 0.340f, 0.022f, 0.642f, 0.095f, 10u, false);
    label(frame, 0.356f, 0.030f, 0.027f * scale, "ROUND   " + to_string(battle_.round_number), jade);
    const Str turn = turns_[turn_].is_ex_turn ? "   EX TURN" : "   TURN";
    label(frame, 0.560f, 0.029f, 0.029f * scale, actor.display() + turn, gold);
    const auto* skill = skill_cursor_ ? ability(actor.known_skills[*skill_cursor_]) : nullptr;
    StrView text = log_;
    if (skill && !skill->description.empty()) text = skill->description;
    if (gene_cursor_ && *gene_cursor_ < gene_descriptions_.size() && !gene_descriptions_[*gene_cursor_].empty())
        text = gene_descriptions_[*gene_cursor_];
    if (item_cursor_ && *item_cursor_ < battle_item_descriptions_.size() &&
        !battle_item_descriptions_[*item_cursor_].empty())
        text = battle_item_descriptions_[*item_cursor_];
    if (equip_cursor_ && *equip_cursor_ < battle_gear_descriptions_.size() &&
        !battle_gear_descriptions_[*equip_cursor_].empty())
        text = battle_gear_descriptions_[*equip_cursor_];
    label(frame, 0.356f, 0.072f, fit_battle_text(0.026f * scale, aspect, 0.610f, text.size()), text, ivory);
    draw_commands(frame, actor, scale, aspect);
}

} // namespace bof3
