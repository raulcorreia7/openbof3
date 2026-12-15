#include "combat.hpp"

#include "draw.hpp"
#include "session.hpp"
#include "sprite.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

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

BattleUnit party_unit(Session& game, usize index) {
    const auto member = game.roster.active[index];
    const auto stats = compute_effective_stats(game.world, member, game.items, game.roster.formation, index);
    const auto& registry = game.world.registry();
    const auto* name = registry.try_get<MemberName>(member);
    BattleUnit unit;
    unit.name = name ? name->name : "Ally " + to_string(index + 1);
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
    unit.form_id = {};
    if (const auto* book = registry.try_get<AbilityBook>(member)) {
        for (u64 skill : book->learned_ids) unit.known_skills.emplace_back(skill);
    }
    return unit;
}

void add_enemy(std::vector<BattleUnit>& units, StrView name, i64 hp, i32 pwr, i32 def, i32 agl, i64 exp, i64 zenny) {
    BattleUnit enemy;
    enemy.name = name;
    enemy.id = static_cast<u32>(units.size() + 1);
    enemy.is_party = false;
    enemy.hp = enemy.max_hp = hp;
    enemy.pwr = pwr;
    enemy.def = def;
    enemy.agl = agl;
    enemy.exp_yield = exp;
    enemy.zenny_yield = zenny;
    enemy.examinable_skills.push_back(venom);
    enemy.drop_item_id = StrId{kHerb};
    units.push_back(std::move(enemy));
}

f32 position_x(bool party, f32 t) {
    return party ? .57f + t * .39f : .43f - t * .39f;
}

void add_encounter(std::vector<BattleUnit>& units, const engine::sim::AreaGridPayload& grid, u64 seed) {
    const auto append = [&](const auto& foe) {
        if (foe.hp > 0) add_enemy(units, foe.name, foe.hp, foe.pwr, foe.def, foe.agl, foe.xp, foe.money);
    };
    if (grid.formations.empty()) {
        // Scripted encounters can define a roster without a random formation table.
        std::ranges::for_each(grid.units, append);
        return;
    }
    const auto& group = grid.formations[seed % grid.formations.size()];
    for (u32 slot : group) {
        if (slot < grid.units.size()) append(grid.units[slot]);
    }
}

usize cycle(usize index, usize count, bool previous) {
    if (previous) return index == 0 ? count - 1 : index - 1;
    return index + 1 == count ? 0 : index + 1;
}

} // namespace

Combat::Combat() {
    bosses.register_all_35_bof3_bosses();
    spells_.register_all_124_bmagic_effects();
}

void Combat::start(Session& game, u64 seed, bool boss, const engine::sim::AreaUnit* opponent) {
    phases_.clear();
    turns_.clear();
    selected_genes_.clear();
    gene_cursor_.reset();
    available_genes_ = game.genes.unlocked_genes;
    time_ = 0;
    fx_ = {};
    party_size_ = game.roster.active.size();
    std::vector<BattleUnit> units;
    units.reserve(party_size_ + (boss || !game.grid ? 1 : game.grid->units.size()));
    for (usize i = 0; i < party_size_; ++i) units.push_back(party_unit(game, i));

    if (opponent) {
        const auto& foe = *opponent;
        add_enemy(units, foe.name, foe.hp, foe.pwr, foe.def, foe.agl, foe.xp, foe.money);
    } else if (boss && boss_index < bosses.bosses.size()) {
        const auto& def = bosses.bosses[boss_index];
        add_enemy(units, def.name, def.max_hp, def.pwr, def.def, def.agl, def.max_hp, def.max_hp / 2);
        phases_ = def.phases;
    } else if (game.grid && game.grid->area_id == game.area.area_id) {
        add_encounter(units, *game.grid, seed);
    }

    const bool training = units.size() == party_size_;
    if (training) add_enemy(units, "Training Goo", 90, 14, 8, 8, 60, 30);
    battle_.start(seed, std::move(units));
    log_ = training ? "Practice encounter" : "Choose a command";
    target_ = party_size_;
    turn_ = 0;
    action_ = Action::Attack;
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
            for (auto& unit : battle_.combatants) unit.statuses.tick_turn_end(unit.hp, unit.max_hp);
            turns_ = battle_.compute_turn_order();
            ++battle_.round_number;
            turn_ = 0;
        }
        BattleUnit& unit = battle_.combatants[turns_[turn_].combatant_id - 1];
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
        const auto& unit = battle_.combatants[i];
        const auto member = game.roster.active[i];
        auto& stats = game.world.registry().get<ActorStats>(member);
        stats.hp = std::min(stats.max_hp, unit.hp);
        stats.ap = unit.ap;
        if (rewards_.victory && unit.alive())
            gained += grant_experience(game.world, member, rewards_.total_exp, {}, game.masters);
    }
    if (!rewards_.victory) {
        log_ = rewards_.game_over ? "Defeat" : "Escaped";
        return;
    }
    game.inventory.zenny += rewards_.total_zenny;
    for (const auto item : rewards_.dropped_items) ++game.inventory.items[item.hash];
    apply_caps_to_inventory(game.world, game.inventory);
    log_ = "Victory   +" + to_string(rewards_.total_exp) + " EXP   +" + to_string(rewards_.total_zenny) + " Zenny";
    if (!rewards_.dropped_items.empty()) log_ += "   Herb x" + to_string(rewards_.dropped_items.size());
    if (gained) log_ += "   Level up!";
}

void Combat::hit(Session& game, BattleCommand cmd) {
    auto& target = battle_.combatants[cmd.target_id - 1];
    const i64 before = target.hp;
    const auto result = battle_.execute_command(cmd, &spells_);
    if (!result.hit) {
        if (!target.is_party) log_ = target.name + " evaded";
        return;
    }
    const auto damage = std::max<i64>(1, evaluate_cap_rule(game.world, "bof3.luau_damage_mod"_id, result.damage));
    target.hp = std::max<i64>(0, before - damage);
    const usize offset = target.is_party ? 0 : party_size_;
    const usize count = target.is_party ? party_size_ : battle_.combatants.size() - party_size_;
    const f32 t = (static_cast<f32>(target.id - 1 - offset) + .5f) / static_cast<f32>(count);
    const f32 x = position_x(target.is_party, t);
    // Automatic turns can hit the same unit several times in one frame.
    std::erase_if(fx_.popups, [x](const auto& popup) { return popup.world_pos.x == x; });
    fx_.emit_damage({x, 0, 0}, damage, result.critical);
    if (result.critical) fx_.trigger_flash(1.0f, .8f, .3f, .35f);
    if (target.is_party) return;
    log_ = target.name + "   -" + to_string(damage) + " HP";
    if (result.critical) log_ += "   Critical!";
}

void Combat::enemy_turn(Session& game, BattleUnit& enemy) {
    auto& units = battle_.combatants;
    auto index = static_cast<usize>(battle_.rng.ai().range(0, party_size_ - 1));
    while (!units[index].alive()) index = cycle(index, party_size_, false);
    BattleCommand cmd{BattleCommandKind::Attack, enemy.id, units[index].id, {}, {}, 0};
    if (!phases_.empty() && battle_.round_number % 2 == 0) {
        for (const auto& phase : phases_) {
            if (static_cast<f64>(enemy.hp) * 100 <= static_cast<f64>(enemy.max_hp) * phase.hp_threshold_pct)
                cmd.ability_or_item_id = phase.signature_spell_id;
        }
        const auto spell = std::ranges::find_if(
            spells_.spells, [&](const auto& def) { return StrId{def.id} == cmd.ability_or_item_id; });
        if (spell != spells_.spells.end() && enemy.ap >= spell->ap_cost) cmd.kind = BattleCommandKind::Ability;
    }
    hit(game, cmd);
}

namespace {

const SpellEffectDef& ability_for(const SpellEffectGraph& graph, const BattleUnit& actor) {
    return *graph.find(std::ranges::contains(actor.known_skills, venom) ? "bmagic011" : "bmagic001");
}

Str transform(Session& game, BattleUnit& actor, const std::vector<Str>& genes, const std::vector<usize>& selection) {
    std::vector<StrView> chosen;
    chosen.reserve(selection.size());
    for (usize index : selection) chosen.emplace_back(genes[index]);
    auto form = fuse_dragon_genes(game.world, game.prototypes, chosen);
    actor.form_id = StrId{form.form_id};
    actor.pwr = stat(actor.pwr * form.pwr_mult);
    actor.def = stat(actor.def * form.def_mult);
    actor.agl = stat(actor.agl * form.agl_mult);
    const auto hp_factor = std::isfinite(form.hp_mult) ? std::max(form.hp_mult, 1.0) : 1.0;
    const auto new_max = static_cast<f64>(actor.max_hp) * hp_factor;
    const auto max_hp = new_max >= static_cast<f64>(std::numeric_limits<i64>::max()) ? std::numeric_limits<i64>::max()
                                                                                     : static_cast<i64>(new_max);
    actor.hp += max_hp - actor.max_hp;
    actor.max_hp = max_hp;
    for (u64 skill : form.granted_abilities) actor.known_skills.emplace_back(skill);
    actor.ap -= 5;
    actor.defending = false;
    return std::move(form.form_id);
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
        const auto& spell = ability_for(spells_, actor);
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
        cmd.kind = BattleCommandKind::Examine;
        const auto result = battle_.execute_command(cmd, &spells_, &game.notes);
        const auto member = game.roster.active[actor.id - 1];
        auto& book = game.world.registry().get_or_emplace<AbilityBook>(member);
        if (result.hit && learn_ability(book, result.learned_skill_id.hash)) {
            log_ = actor.name + " learned Venom";
        } else {
            log_ = "No new skill";
        }
        return true;
    }
    case Action::Pilfer:
        if (!enemy.drop_item_id) {
            log_ = "Nothing left to steal";
            return false;
        }
        ++game.inventory.items[enemy.drop_item_id.hash];
        apply_caps_to_inventory(game.world, game.inventory);
        enemy.drop_item_id = {};
        actor.defending = false;
        log_ = actor.name + " stole an Herb";
        return true;
    case Action::Dragon:
        if (actor.form_id || actor.ap < 5 || available_genes_.empty()) {
            log_ = "Fusion requires 5 AP, an unlocked gene and human form";
            return false;
        }
        if (!gene_cursor_) {
            gene_cursor_ = 0;
            log_ = "Choose genes, then Fuse";
            return false;
        }
        if (*gene_cursor_ < available_genes_.size()) {
            if (!std::erase(selected_genes_, *gene_cursor_)) selected_genes_.push_back(*gene_cursor_);
            return false;
        }
        if (selected_genes_.empty()) {
            log_ = "Select at least one gene";
            return false;
        }
        log_ = actor.name + " transformed into " + transform(game, actor, available_genes_, selected_genes_);
        fx_.trigger_flash(.5f, 1, .9f, .5f);
        selected_genes_.clear();
        gene_cursor_.reset();
        return true;
    case Action::Herb: {
        auto it = game.inventory.items.find(kHerb);
        if (it == game.inventory.items.end() || it->second <= 0 || actor.hp == actor.max_hp) {
            log_ = actor.hp == actor.max_hp ? "Already at full HP" : "No Herbs left";
            return false;
        }
        if (--it->second == 0) game.inventory.items.erase(it);
        cmd.kind = BattleCommandKind::Item;
        log_ = actor.name + " used an Herb";
        break;
    }
    case Action::Defend:
        cmd.kind = BattleCommandKind::Defend;
        log_ = actor.name + " is defending";
        break;
    case Action::Escape:
        cmd.kind = BattleCommandKind::Escape;
        break;
    }
    return battle_.execute_command(cmd).executed;
}

bool Combat::update(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    time_ += dt;
    fx_.step(dt);
    if (!battle_.active) return (pressed & (HostInputConfirm | HostInputCancel)) != 0;
    if (pressed & HostInputCancel) {
        if (!gene_cursor_) action_ = Action::Escape;
        gene_cursor_.reset();
        selected_genes_.clear();
        return false;
    }
    if (pressed & (HostInputUp | HostInputDown)) {
        const bool previous = (pressed & HostInputUp) != 0;
        if (gene_cursor_)
            *gene_cursor_ = cycle(*gene_cursor_, available_genes_.size() + 1, previous);
        else
            action_ = static_cast<Action>(cycle(static_cast<usize>(action_), actions.size(), previous));
    }
    if (!gene_cursor_ && (pressed & (HostInputLeft | HostInputRight))) select_target((pressed & HostInputLeft) != 0);
    if (!(pressed & HostInputConfirm)) return false;
    auto& actor = battle_.combatants[turns_[turn_].combatant_id - 1];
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

void draw_side(RenderFrameOutput& frame, Span<const BattleUnit> side, u32 focus, bool boss, f32 aspect, f32 time) {
    if (side.empty()) return;
    const auto count = static_cast<f32>(side.size());
    const f32 height = std::min(boss ? .235f : .158f, .52f * aspect / count);
    for (usize i = 0; i < side.size(); ++i) {
        const auto& unit = side[i];
        if (!unit.alive()) continue;
        const f32 t = (static_cast<f32>(i) + .5f) / count;
        const f32 x = position_x(unit.is_party, t);
        const f32 y = .615f - .1f * t;
        const f32 stride = std::sin(time * 4 + t * 5);
        const f32 w = height * .37f / aspect;
        rect(frame, x - w, y - .005f, 2 * w, .011f, {.09f, .18f, .17f, .71f}, 5);
        if (unit.is_party && !unit.form_id) {
            draw_actor(frame, {x, y}, height, aspect, actor_index(unit.name, static_cast<u32>(i)), true, 7, stride);
        } else {
            monster(frame, {x, y + stride * .005f}, height, aspect, boss || unit.is_party, static_cast<u32>(i));
        }
        if (unit.id == focus)
            triangle(frame, {x - .013f, y - height - .058f}, {x + .013f, y - height - .058f}, {x, y - height - .026f},
                     gold, 8);
    }
}

} // namespace

void Combat::draw_commands(RenderFrameOutput& frame, const BattleUnit& actor, f32 scale) const {
    const usize cursor = gene_cursor_.value_or(static_cast<usize>(action_));
    const usize count = gene_cursor_ ? available_genes_.size() + 1 : actions.size();
    const usize first = cursor / actions.size() * actions.size();
    for (usize i = first; i < std::min(first + actions.size(), count); ++i) {
        const f32 x = (i - first < 4) ? .035f : .275f;
        const f32 y = .733f + static_cast<f32>(i % 4) * .054f;
        if (i == cursor) rect(frame, x - .009f, y, .222f, .05f, gold);
        Str title;
        if (gene_cursor_) {
            title = i == available_genes_.size() ? "Fuse" : available_genes_[i];
            if (std::ranges::contains(selected_genes_, i)) title.insert(0, "+ ");
        } else if (i == static_cast<usize>(Action::Ability)) {
            const auto& spell = ability_for(spells_, actor);
            title = StrId{spell.id} == venom ? "Venom" : "Flare";
            title += "   " + to_string(spell.ap_cost) + " AP";
        } else {
            title = actions[i];
        }
        label(frame, x, y + .005f, .033f * scale, title, i == cursor ? navy : ivory);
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
        label(frame, .552f, y, .031f * scale, member.name, ink);
        label(frame, .697f, y, .031f * scale, to_string(member.hp) + " HP", ink);
        label(frame, .84f, y, .031f * scale, to_string(member.ap) + " AP", ink);
    }
    label(frame, .035f, .954f, .025f * scale, "Up / Down   Command     Left / Right   Target     Confirm   Act", jade);
}

void Combat::draw(RenderFrameOutput& frame, f32 aspect) const {
    const f32 scale = std::clamp(aspect * .75f, .26f, 1.0f);
    frame.status_banner = log_;
    landscape(frame, aspect);
    const auto units = Span<const BattleUnit>{battle_.combatants};
    const u32 active = battle_.active ? turns_[turn_].combatant_id : 0;
    draw_side(frame, units.first(party_size_), active, false, aspect, time_);
    draw_side(frame, units.subspan(party_size_), battle_.active ? units[target_].id : 0, !phases_.empty(), aspect,
              time_);
    if (party_size_) frame.primary_hp = units.front().hp;
    for (const auto& popup : fx_.popups) {
        label(frame, popup.world_pos.x, .34f - popup.world_pos.y * .11f, .065f * scale, "-" + to_string(popup.value),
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
    const Str turn = turns_[turn_].is_ex_turn ? "   EX TURN" : "   TURN";
    label(frame, .702f, .03f, .036f * scale, actor.name + turn, gold);
    label(frame, .413f, .09f, .031f * scale, log_, ivory);
    draw_commands(frame, actor, scale);
}

} // namespace bof3
