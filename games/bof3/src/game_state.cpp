#include <bof3/game_state.hpp>
#include <bof3/rpg_formulas.hpp>
#include <engine/sim/snapshot.hpp>

#include "save_diary.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace bof3 {

using engine::sim::LuauRuleContext;
using engine::sim::RuleStage;
using engine::sim::SimWorld;

void register_game_pipelines(SimWorld& world) {
    auto& damage_pipe = world.rules().get_or_create<DamageContext>(kPipeDamageFormula);
    damage_pipe.add_rule("bof3.base_damage"_id, RuleStage::Resolve, 10, [](DamageContext& ctx, bool&) {
        const i64 raw = std::max<i64>(1, (ctx.attacker_pwr * 2) - ctx.defender_def);
        ctx.damage = ctx.critical ? (raw * 2) : raw;
    });

    auto& price_pipe = world.rules().get_or_create<ShopPriceContext>(kPipeShopPrice);
    price_pipe.add_rule("bof3.base_price"_id, RuleStage::Resolve, 10, [](ShopPriceContext& ctx, bool&) {
        u32 percent = 100;
        if (ctx.rate == ShopRate::Flier) percent = 70;
        if (ctx.rate == ShopRate::Coupons) percent = 80;
        // Retail item IDs use category + 1 in the high word. The five original
        // diary shortcuts have no category word and cannot denote antiques.
        const auto category = static_cast<u32>(ctx.proto_id >> 32) - 1u;
        ctx.final_price = ctx.is_sell ? shop_sell_price(ctx.base_price, category, static_cast<u32>(ctx.proto_id),
                                                        ctx.rate == ShopRate::Antiques)
                                      : shop_buy_price(ctx.base_price, percent);
    });

    auto& turn_pipe = world.rules().get_or_create<TurnOrderContext>(kPipeTurnOrder);
    turn_pipe.add_rule("bof3.agl_sort"_id, RuleStage::Resolve, 10, [](TurnOrderContext& ctx, bool&) {
        if (!ctx.combatants || !ctx.order) return;
        ctx.order->resize(ctx.combatants->size());
        std::ranges::iota(*ctx.order, usize{0});
        std::ranges::stable_sort(*ctx.order,
                                 [&](usize a, usize b) { return (*ctx.combatants)[a].agl > (*ctx.combatants)[b].agl; });
    });

    // Ensure Luau-accessible cap & damage override pipelines exist cleanly.
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.stat_clamp_hp"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.stat_clamp_pwr"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.stat_clamp_level"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.party_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.gear_slot_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.stack_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.zenny_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.village_food_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.gene_limit"_id);
    (void)world.rules().get_or_create<LuauRuleContext>("bof3.luau_damage_mod"_id);
}

i64 evaluate_cap_rule(SimWorld& world, StrId rule_id, i64 value) {
    auto& pipe = world.rules().get_or_create<LuauRuleContext>(rule_id);
    LuauRuleContext ctx{};
    ctx.value = static_cast<f64>(value);
    (void)pipe.execute(ctx);
    return static_cast<i64>(std::llround(ctx.value));
}

void apply_caps_to_actor(SimWorld& world, ActorStats& stats) {
    stats.max_hp = evaluate_cap_rule(world, "bof3.stat_clamp_hp"_id, stats.max_hp);
    stats.hp = std::min(stats.hp, stats.max_hp);
    stats.pwr = evaluate_cap_rule(world, "bof3.stat_clamp_pwr"_id, stats.pwr);
    stats.def = evaluate_cap_rule(world, "bof3.stat_clamp_pwr"_id, stats.def);
    stats.agl = evaluate_cap_rule(world, "bof3.stat_clamp_pwr"_id, stats.agl);
    stats.intel = evaluate_cap_rule(world, "bof3.stat_clamp_pwr"_id, stats.intel);
    stats.level = static_cast<u32>(std::max<i64>(1, evaluate_cap_rule(world, "bof3.stat_clamp_level"_id, stats.level)));

    const i64 max_slots = evaluate_cap_rule(world, "bof3.gear_slot_limit"_id, static_cast<i64>(stats.equipment.size()));
    if (max_slots >= 0 && static_cast<usize>(max_slots) < stats.equipment.size()) {
        stats.equipment.resize(static_cast<usize>(max_slots));
    }
}

void apply_caps_to_party(SimWorld& world, Party& party) {
    const i64 max_members = evaluate_cap_rule(world, "bof3.party_limit"_id, static_cast<i64>(party.members.size()));
    if (max_members >= 0 && static_cast<usize>(max_members) < party.members.size()) {
        party.members.resize(static_cast<usize>(max_members));
    }
}

void apply_caps_to_inventory(SimWorld& world, Inventory& inv) {
    inv.zenny = std::max<i64>(0, evaluate_cap_rule(world, "bof3.zenny_limit"_id, inv.zenny));
    for (auto& [proto_id, count] : inv.items) {
        (void)proto_id;
        count = std::max<i64>(0, evaluate_cap_rule(world, "bof3.stack_limit"_id, count));
    }
}

i64 shop_price(SimWorld& world, const ShopEntry& item, bool selling, ShopRate rate) {
    ShopPriceContext ctx{item.proto_id, item.base_price, item.base_price, selling, rate};
    (void)world.rules().get_or_create<ShopPriceContext>(kPipeShopPrice).execute(ctx);
    return ctx.final_price;
}

bool shop_buy_item(SimWorld& world, Inventory& inv, ShopStock& shop, u64 proto_id, i64 qty, ShopRate rate) {
    if (qty <= 0) return false;
    auto it = std::ranges::find_if(shop.entries, [proto_id](const ShopEntry& e) { return e.proto_id == proto_id; });
    if (it == shop.entries.end() || it->stock < qty) return false;

    const auto price = shop_price(world, *it, false, rate);
    if (price < 0 || inv.zenny < 0 || price > inv.zenny / qty) return false;
    const auto held = inv.items.find(proto_id);
    if (held != inv.items.end() && held->second > std::numeric_limits<i64>::max() - qty) return false;
    const i64 total_cost = price * qty;

    inv.zenny -= total_cost;
    it->stock -= qty;
    inv.items[proto_id] += qty;
    apply_caps_to_inventory(world, inv);
    return true;
}

bool shop_sell_item(SimWorld& world, Inventory& inv, u64 proto_id, i64 qty, i64 base_price, ShopRate rate) {
    if (qty <= 0) return false;
    auto it = inv.items.find(proto_id);
    if (it == inv.items.end() || it->second < qty) return false;

    const auto price = shop_price(world, {proto_id, base_price, 0}, true, rate);
    if (price < 0 || inv.zenny < 0 || price > (std::numeric_limits<i64>::max() - inv.zenny) / qty) return false;

    it->second -= qty;
    if (it->second == 0) inv.items.erase(it);
    inv.zenny += price * qty;
    apply_caps_to_inventory(world, inv);
    return true;
}

void resolve_battle_round(SimWorld& world, BattleState& battle) {
    if (!battle.active || battle.combatants.empty()) return;

    std::vector<usize> order;
    TurnOrderContext tctx{&battle.combatants, &order};
    (void)world.rules().get_or_create<TurnOrderContext>(kPipeTurnOrder).execute(tctx);

    auto& dpipe = world.rules().get_or_create<DamageContext>(kPipeDamageFormula);
    auto& lpipe = world.rules().get_or_create<LuauRuleContext>("bof3.luau_damage_mod"_id);

    for (const usize actor_idx : order) {
        auto& actor = battle.combatants[actor_idx];
        if (actor.hp <= 0) continue;

        // Pick first living opponent
        auto target_it = std::ranges::find_if(
            battle.combatants, [&](const BattleCombatant& c) { return c.hp > 0 && c.is_enemy != actor.is_enemy; });
        if (target_it == battle.combatants.end()) break;

        DamageContext dctx{actor.pwr, target_it->def, 1, false};
        (void)dpipe.execute(dctx);
        LuauRuleContext lctx{};
        lctx.value = static_cast<f64>(dctx.damage);
        (void)lpipe.execute(lctx);
        dctx.damage = std::max<i64>(1, static_cast<i64>(std::llround(lctx.value)));

        target_it->hp = std::max<i64>(0, target_it->hp - dctx.damage);
    }

    ++battle.turn_index;
    const bool any_enemy_alive =
        std::ranges::any_of(battle.combatants, [](const BattleCombatant& c) { return c.is_enemy && c.hp > 0; });
    const bool any_ally_alive =
        std::ranges::any_of(battle.combatants, [](const BattleCombatant& c) { return !c.is_enemy && c.hp > 0; });
    if (!any_enemy_alive || !any_ally_alive) {
        battle.active = false;
        battle.victory = !any_enemy_alive && any_ally_alive;
    }
}

SaveBlob capture_party_state(const SimWorld& world, const FieldArea& area, const Party& party, const Inventory& inv) {
    SaveBlob blob{};
    blob.area_id = area.area_id;
    blob.area_width = area.width;
    blob.area_height = area.height;
    blob.player_pos = area.player_pos;
    blob.zenny = inv.zenny;
    blob.inventory_items.reserve(inv.items.size());
    for (const auto& [proto_id, qty] : inv.items) {
        blob.inventory_items.emplace_back(proto_id, qty);
    }
    std::ranges::sort(blob.inventory_items);

    blob.party_stats.reserve(party.members.size());
    for (const entt::entity e : party.members) {
        if (const auto* st = world.registry().try_get<ActorStats>(e)) {
            blob.party_stats.push_back(*st);
        }
    }

    return blob;
}

SaveBlob save_slice_state(const SimWorld& world, const FieldArea& area, const Party& party, const Inventory& inv) {
    auto blob = capture_party_state(world, area, party, inv);
    blob.ecs_snapshot_json =
        engine::sim::save_world_json(world.registry(), &world.dynamic_storage(), &world.mod_saves());
    return blob;
}

bool load_slice_state(SimWorld& world, const SaveBlob& blob, FieldArea& out_area, Party& out_party,
                      Inventory& out_inv) {
    if (!engine::sim::load_world_json(world.registry(), blob.ecs_snapshot_json, &world.dynamic_storage(),
                                      &world.mod_saves())) {
        return false;
    }

    restore_party_state(world, blob, out_area, out_party, out_inv);
    return true;
}

void restore_party_state(SimWorld& world, const SaveBlob& blob, FieldArea& out_area, Party& out_party,
                         Inventory& out_inv) {
    out_area.area_id = blob.area_id;
    out_area.width = blob.area_width;
    out_area.height = blob.area_height;
    out_area.player_pos = blob.player_pos;

    out_inv.items.clear();
    out_inv.zenny = blob.zenny;
    for (const auto& [proto_id, qty] : blob.inventory_items) {
        out_inv.items[proto_id] = qty;
    }

    out_party.members.clear();
    out_party.members.reserve(blob.party_stats.size());
    for (const ActorStats& st : blob.party_stats) {
        const entt::entity e = world.registry().create();
        world.registry().emplace<ActorStats>(e, st);
        out_party.members.push_back(e);
    }
}

} // namespace bof3
