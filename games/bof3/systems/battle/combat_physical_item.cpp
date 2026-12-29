#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <vector>

namespace bof3::battle {
namespace {

constexpr i64 kFallbackItemMagnitude = 50;
constexpr i32 kPercentRollMax = 99;
constexpr u32 kWeaponDeathClaws = 0x1Bu;
constexpr u32 kWeaponHiddenDagger = 0x3Fu;
constexpr u32 kWeaponLifestealer = 0x44u;

[[nodiscard]] ::core::Opt<Item> ResolveCombatItem(const GameContent* content, const CombatOptions& opts, u32 id) {
    return internal::ResolveCombatCatalog(content, opts).ResolveItem(id);
}

[[nodiscard]] u32 ComputePartyDefenseAvg(const BattleRoster& roster, Span<const BattlerId> allies, i64 target_defense,
                                         const CombatFormulas& formulas) noexcept {
    i64 total = 0;
    usize count = 0u;
    for (const BattlerId id : allies) {
        const BattleActor* actor = roster.Find(id);
        if (actor == nullptr) continue;
        total += actor->stats.defense;
        ++count;
    }
    if (count == 0u) return static_cast<u32>(std::max<i64>(0, target_defense / 2));
    const i64 value = formulas.party_defense != nullptr ? formulas.party_defense(total, count, target_defense)
                                                        : BattlePartyDefense(total, count, target_defense);
    return static_cast<u32>(std::max<i64>(0, value));
}

struct AttackContext {
    BattlerId actor = kInvalidBattlerId;
    BattlerId target = kInvalidBattlerId;
    party::ResolvedAttributes atk{};
    party::ResolvedAttributes def{};
    Combatant def_comb{};
    CombatFlags atk_flags{};
    CombatFlags def_flags{};
    u32 party_def = 0u;
    u16 target_status = 0u;
    u8 hits = 1u;
    bool charging = false;
    bool guarding = false;
    bool attacker_is_ally = true;
    bool target_is_ally = false;
    bool has_death_touch = false;
};

[[nodiscard]] bool HasDeathTouchWeapon(const BattleActor& actor) noexcept {
    if (actor.flags.death_touch) return true;
    const u32 weapon = actor.equipment.Get(party::EquipSlot::Weapon);
    return weapon == kWeaponDeathClaws || weapon == kWeaponHiddenDagger || weapon == kWeaponLifestealer;
}

[[nodiscard]] bool RollAsymmetricPhysicalHit(const BattleDamage& damage_rules, const AttackContext& ctx,
                                             bool attacker_blind, sim::DeterministicRng& rng) noexcept {
    if (damage_rules.status_blocks_hit(ctx.target_status)) return true;
    if (attacker_blind && rng.RangeU32(0u, 1u) != 0u) return false;
    if (ctx.target_is_ally) {
        const i32 evasion_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.def.evasion), 0, 100);
        return damage_rules.party_hit_lands(
            BattleHitInput{.threshold = evasion_pct, .percent_roll = rng.RangeI32(0, kPercentRollMax)});
    }
    if (ctx.attacker_is_ally && ctx.atk_flags.always_hits) return true;
    if (ctx.def_flags.enemy_event_evade && rng.RangeU32(0u, 1u) != 0u) return false;
    if (!ctx.attacker_is_ally) return true;
    const i32 acc_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.atk.accuracy), 0, 100);
    return damage_rules.enemy_hit_lands(
        BattleHitInput{.threshold = acc_pct, .percent_roll = rng.RangeI32(0, kPercentRollMax)});
}

void ApplyPhysicalHitWakeAndDeathTouch(BattleRoster& roster, const AttackContext& ctx, sim::DeterministicRng& rng,
                                       sim::EventBus* bus, ActionOutcome& out) noexcept {
    BattleActor* target_actor = roster.Find(ctx.target);
    if (target_actor == nullptr) return;
    constexpr u32 kWakeStatusMask = static_cast<u32>(kBattleStatusSleeping | kBattleStatusConfused);
    if ((target_actor->ailments.mask & kWakeStatusMask) != 0u) {
        if ((target_actor->ailments.mask & kBattleStatusSleeping) != 0u) {
            target_actor->ailments.turns[static_cast<usize>(std::countr_zero(u32{kBattleStatusSleeping}))] = 0u;
        }
        if ((target_actor->ailments.mask & kBattleStatusConfused) != 0u) {
            target_actor->ailments.turns[static_cast<usize>(std::countr_zero(u32{kBattleStatusConfused}))] = 0u;
        }
        target_actor->ailments.mask &= ~kWakeStatusMask;
    }
    if (ctx.has_death_touch && target_actor->vitals.Alive() &&
        target_actor->affinity.resistance[kDeathResistIndex] < kDeathResistImmuneMin &&
        rng.RangeU32(0u, kDeathTouchRollMod - 1u) == 0u) {
        bool dt_fainted = false;
        CombatResolver::ApplyDamageAndEvents(roster, ctx.actor, ctx.target, target_actor->vitals.hp, false, false, bus,
                                             dt_fainted);
        out.death_touch_ko = true;
        out.fainted = out.fainted || dt_fainted;
    }
}

void TryResolveCounter(const CombatResolver& resolver, BattleRoster& roster, const AttackContext& ctx,
                       FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                       ActionOutcome& out) {
    constexpr u16 kCounterBlockedStatus =
        static_cast<u16>(kBattleStatusSleeping | kBattleStatusParalyzed | BattleSelection::kStatusPetrified |
                         BattleSelection::kStatusEgg | BattleSelection::kStatusKo);
    const BattleActor* def_actor = roster.Find(ctx.target);
    const u16 live_status = static_cast<u16>(def_actor != nullptr ? def_actor->ailments.mask : 0u);
    if (!out.hit || out.fainted || !ctx.def_flags.can_counter || def_actor == nullptr || !def_actor->vitals.Alive() ||
        ((ctx.target_status | live_status) & kCounterBlockedStatus) != 0u) {
        return;
    }
    i32 chance = static_cast<i32>(ctx.def_flags.reprisal_pct);
    if (ctx.target_is_ally && formation == FormationId::Attack && ctx.def_comb.slot == 0u) {
        chance = std::min<i32>(static_cast<i32>(internal::kPercentFull), chance * 2);
    }
    if (!rng.RollPercent(chance, ctx.target_is_ally)) return;
    bool ccrit = false;
    const BattleActor* atk_actor = roster.Find(ctx.actor);
    const u16 atk_status = static_cast<u16>(atk_actor != nullptr ? atk_actor->ailments.mask : 0u);
    const i64 cdmg = resolver.RollPhysicalDamage(ctx.def, ctx.atk, ctx.party_def, atk_status, false, false, formation,
                                                 !ctx.target_is_ally, ctx.def_flags, ctx.atk_flags, opts, rng, ccrit);
    bool afainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, ctx.target, ctx.actor, cdmg, ccrit, false, bus, afainted);
    out.countered = true;
}

AttackContext BuildAttackContext(BattleRoster& roster, BattlerId actor_id, BattlerId target_id, BattleActor& atk_actor,
                                 const BattleActor& def_actor, Span<const BattlerId> allies,
                                 const CombatFormulas& formulas) noexcept {
    AttackContext ctx{
        .actor = actor_id,
        .target = target_id,
        .atk = atk_actor.stats,
        .def = def_actor.stats,
        .def_comb = def_actor.combatant,
        .atk_flags = atk_actor.flags,
        .def_flags = def_actor.flags,
        .party_def = ComputePartyDefenseAvg(roster, allies, def_actor.stats.defense, formulas),
        .target_status = static_cast<u16>(def_actor.ailments.mask),
        .hits = std::max<u8>(1u, atk_actor.flags.combo_hits),
        .charging = atk_actor.flags.charging,
        .guarding = def_actor.combatant.guarding,
        .attacker_is_ally = atk_actor.combatant.is_ally,
        .target_is_ally = def_actor.combatant.is_ally,
        .has_death_touch = HasDeathTouchWeapon(atk_actor),
    };
    atk_actor.flags.charging = false;
    atk_actor.flags.power_boost = false;
    atk_actor.flags.focus_counter = 0u;
    return ctx;
}

void ResolveOffensiveItemEffect(BattleRoster& roster, BattlerId actor, BattlerId target, i64 magnitude, u16 elems,
                                FormationId formation, const CombatOptions& opts, sim::DeterministicRng& rng,
                                sim::EventBus* bus, ActionOutcome& out) {
    const BattleActor* atk_actor = roster.Find(actor);
    const BattleActor* def_actor = roster.Find(target);
    const i64 caster_int = atk_actor != nullptr ? atk_actor->stats.intelligence : 0;
    const i64 target_int = def_actor != nullptr ? def_actor->stats.intelligence : 0;
    const bool target_is_ally = def_actor != nullptr && def_actor->combatant.is_ally;
    const bool guarding = def_actor != nullptr && def_actor->combatant.guarding;
    const bool immune = def_actor != nullptr && def_actor->flags.damage_immune;
    const ElementalAffinity* aff = def_actor != nullptr ? &def_actor->affinity : nullptr;

    i64 dmg = CombatResolver::RollMagicDamage(magnitude, caster_int, target_int, elems, aff, formation, target_is_ally,
                                              guarding, immune, opts, rng);
    if (dmg > 0 && opts.scaling != nullptr && opts.scaling->IsActive()) {
        sim::scaling::ItemScaleRequest req{};
        req.value = dmg;
        req.kind = sim::scaling::ItemEffectKind::Damage;
        req.user_int = caster_int;
        req.user_pwr = atk_actor != nullptr ? atk_actor->stats.power : 0;
        req.defender_int = target_int;
        req.magic_int_scaling = static_cast<i32>(internal::kPercentFull);
        req.is_party = !target_is_ally;
        req.party_avg_level = opts.party_avg_level;
        dmg = std::max<i64>(1, extras::ScaleBattleItemEffect(*opts.scaling, req));
    }
    bool fainted = false;
    CombatResolver::ApplyDamageAndEvents(roster, actor, target, dmg, false, false, bus, fainted);
    out.hit = true;
    out.healed = dmg < 0;
    out.fainted = fainted;
    out.total_amount = std::abs(dmg);
    out.hits_landed = 1u;
}

bool ConsumeBattleItem(party::Inventory* inventory, const Item* item) {
    if (inventory == nullptr || item == nullptr) return false;
    const ::core::StrID stack_id = internal::MakeDropStackId(item->category, item->id);
    if (party::StackCount(*inventory, stack_id) > 0 && party::RemoveStack(*inventory, stack_id, 1)) return true;
    if (!item->name.empty()) {
        const ::core::StrID name_id(item->name);
        return party::StackCount(*inventory, name_id) > 0 && party::RemoveStack(*inventory, name_id, 1);
    }
    return false;
}

void ApplyHealApItem(BattleRoster& roster, BattlerId target, i64 magnitude, ActionOutcome& out) noexcept {
    if (BattleActor* actor = roster.Find(target)) {
        const i64 max_ap = actor->stats.max_ap > 0 ? actor->stats.max_ap : actor->vitals.ap + magnitude;
        actor->vitals.ap = std::min(max_ap, actor->vitals.ap + magnitude);
    }
    out.hit = true;
    out.healed = true;
    out.total_amount = magnitude;
    out.hits_landed = 1u;
}

} // namespace

ActionOutcome CombatResolver::ResolveAttack(BattleRoster& roster, BattlerId actor, BattlerId target,
                                            Span<const BattlerId> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng,
                                            sim::EventBus* bus) const {
    ActionOutcome out{.executed = true};
    BattleActor* atk_actor = roster.Find(actor);
    if (atk_actor == nullptr) return out;
    if (opts.influence != nullptr) {
        target = ResolveInfluenceTarget(roster, *opts.influence, actor, target, false, false);
    }
    BattleActor* def_actor = roster.Find(target);
    if (def_actor == nullptr) return out;

    const AttackContext ctx = BuildAttackContext(roster, actor, target, *atk_actor, *def_actor, allies, m_formulas);
    const bool attacker_blind = (atk_actor->ailments.mask & kBattleStatusBlind) != 0u;
    for (u8 h = 0u; h < ctx.hits; ++h) {
        if (!RollAsymmetricPhysicalHit(m_formulas.damage, ctx, attacker_blind, rng)) {
            bool fainted = false;
            ApplyDamageAndEvents(roster, actor, target, 0, false, true, bus, fainted);
            continue;
        }
        bool crit = false;
        const i64 dmg =
            RollPhysicalDamage(ctx.atk, ctx.def, ctx.party_def, ctx.target_status, ctx.charging, ctx.guarding,
                               formation, ctx.target_is_ally, ctx.atk_flags, ctx.def_flags, opts, rng, crit);
        bool fainted = false;
        ApplyDamageAndEvents(roster, actor, target, dmg, crit, false, bus, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount += dmg;
        ++out.hits_landed;
        if (dmg > 0) {
            ApplyPhysicalHitWakeAndDeathTouch(roster, ctx, rng, bus, out);
        }
    }

    TryResolveCounter(*this, roster, ctx, formation, opts, rng, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const BattlerId target = choice.target.Valid() ? choice.target : actor;
    BattleActor* target_actor = roster.Find(target);
    if (target_actor == nullptr) return out;

    const auto resolved_item = ResolveCombatItem(content, opts, choice.action_id);
    const Item* item = resolved_item.has_value() ? &*resolved_item : nullptr;
    if (inventory == nullptr || !ConsumeBattleItem(inventory, item)) {
        return ActionOutcome{.executed = false};
    }
    out.item_consumed = true;

    i64 magnitude =
        (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kFallbackItemMagnitude;
    const ItemEffectKind kind = item != nullptr ? ClassifyBattleItem(*item) : ItemEffectKind::HealHp;

    if (kind == ItemEffectKind::OffensiveDamage) {
        const u16 elems = item != nullptr ? static_cast<u16>(item->elements) : 0u;
        ResolveOffensiveItemEffect(roster, actor, target, magnitude, elems, formation, opts, rng, bus, out);
        return out;
    }
    if (opts.scaling != nullptr && opts.scaling->IsActive() &&
        (kind == ItemEffectKind::HealHp || kind == ItemEffectKind::HealAp || kind == ItemEffectKind::Revive)) {
        const BattleActor* user_actor = roster.Find(actor);
        sim::scaling::ItemScaleRequest req{};
        req.value = magnitude;
        req.kind = kind == ItemEffectKind::HealAp ? sim::scaling::ItemEffectKind::RestoreAp
                                                  : sim::scaling::ItemEffectKind::HealHp;
        req.user_int = user_actor != nullptr ? user_actor->stats.intelligence : 0;
        req.target_hp = target_actor->vitals.hp;
        const i64 max_pool = kind == ItemEffectKind::HealAp ? target_actor->stats.max_ap : target_actor->stats.max_hp;
        req.target_max_pool = max_pool > 0 ? max_pool : magnitude;
        req.healing_int_scaling = static_cast<i32>(internal::kPercentFull);
        req.is_party = target_actor->combatant.is_ally;
        req.party_avg_level = opts.party_avg_level;
        magnitude = std::max<i64>(1, ScaleBattleItemEffect(*opts.scaling, req));
    }
    if (kind == ItemEffectKind::HealAp) {
        ApplyHealApItem(roster, target, magnitude, out);
        return out;
    }
    if (kind == ItemEffectKind::CureStatus) {
        target_actor->ailments.mask &= ~internal::kCureStatusMask;
        out.hit = true;
        out.healed = true;
        out.hits_landed = 1u;
        return out;
    }
    internal::ApplyHealOrReviveEffect(roster, actor, target, magnitude, kind == ItemEffectKind::Revive, opts, bus, out);
    return out;
}

RewardSummary CombatResolver::AwardVictory(BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                           Span<const BattlerId> party_actors, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus,
                                           party::PartyRoster* party_roster) const {
    const BattleRewards& reward_rules = m_formulas.rewards;
    RewardSummary out{};
    for (const Enemy& e : defeated_enemies) {
        out.total_xp = reward_rules.exp_added({out.total_xp, static_cast<i64>(std::max(0, e.xp))});
        out.total_zenny += static_cast<i64>(std::max(0, e.money));
        if (e.drop.id != 0u && e.drop.rate > 0u) {
            const i32 pct = std::clamp<i32>(static_cast<i32>(e.drop.rate), 1, static_cast<i32>(internal::kPercentFull));
            if (rng.RollPercent(pct, true)) out.drops.emplace_back(e.drop.id, e.drop.category);
        }
    }
    if (opts.midas_stone) out.total_zenny += out.total_zenny >> 1;

    std::vector<BattlerId> survivors{};
    survivors.reserve(party_actors.size());
    for (const BattlerId member : party_actors) {
        const BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        const bool blocked = !actor->vitals.Alive();
        if (reward_rules.exp_recipient({.blocked = blocked, .action_flags = 0u})) survivors.push_back(member);
    }

    out.survivor_count = survivors.size();
    out.xp_per_survivor = DivideExperienceAmongSurvivors(out.total_xp, out.survivor_count);

    for (const BattlerId member : survivors) {
        BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        actor->experience.total_exp = reward_rules.exp_added({actor->experience.total_exp, out.xp_per_survivor});
        if (party_roster != nullptr && actor->source_character.has_value()) {
            if (party::Character* ch = party_roster->Find(*actor->source_character)) {
                ch->progression.total_exp = reward_rules.exp_added({ch->progression.total_exp, out.xp_per_survivor});
            }
        }
    }
    (void)bus;

    if (inventory != nullptr) {
        inventory->currency += out.total_zenny;
        out.zenny_deposited = true;
        for (const auto& [item_id, category] : out.drops) {
            const ::core::StrID stack_id = internal::MakeDropStackId(category, item_id);
            if (party::AddStack(*inventory, stack_id, 1) > 0) ++out.drops_deposited;
        }
    }
    return out;
}

} // namespace bof3::battle
