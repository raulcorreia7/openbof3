#include <bof3/extras/gameplay_fixes.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include "combat_actions_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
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
        if (actor == nullptr || !actor->vitals.Alive() || actor->combatant.escaped || actor->flags.fused_into_dragon)
            continue;
        total = SaturatingAdd(total, actor->stats.defense);
        ++count;
    }

    const i64 value = formulas.party_defense != nullptr ? formulas.party_defense(total, count, target_defense)
                                                        : BattlePartyDefense(total, count, target_defense);
    return ::core::SaturateCast<u32>(value);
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
                                             bool attacker_blind, const sim::RulePipelineRegistry* rules,
                                             sim::DeterministicRng& rng) noexcept {
    if (damage_rules.status_blocks_hit(ctx.target_status)) return true;
    if (attacker_blind && rng.RangeU32(0u, 1u) != 0u) return false;
    if (ctx.target_is_ally) {
        const i32 evasion_pct = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.def.evasion), 0, 100);
        const f64 base_hit = static_cast<f64>(100 - evasion_pct);
        const auto ruled = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.hit"}, base_hit, "party");
        const i32 eff_evasion =
            ruled.cancelled ? evasion_pct : ::core::ClampTo<i32>(100 - ::core::math::RoundI32(ruled.value), 0, 100);
        return damage_rules.party_hit_lands(
            BattleHitInput{.threshold = eff_evasion, .percent_roll = rng.RangeI32(0, kPercentRollMax)});
    }
    if (ctx.attacker_is_ally && ctx.atk_flags.always_hits) return true;
    if (ctx.def_flags.enemy_event_evade && damage_rules.evade_roll(rng.RangeU32(0u, 1u))) return false;
    if (!ctx.attacker_is_ally) return true;
    const i32 base_acc = ::core::ClampTo<i32>(::core::math::RoundI32(ctx.atk.accuracy), 0, 100);
    const auto ruled =
        bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.hit"}, static_cast<f64>(base_acc), "enemy");
    const i32 acc_pct = ruled.cancelled ? base_acc : ::core::ClampTo<i32>(::core::math::RoundI32(ruled.value), 0, 100);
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
        target_actor->affinity.resistance[kRankIndexDeath] < kDeathResistImmuneMin &&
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
        static_cast<u16>(kBattleStatusConfused | kBattleStatusSleeping | kBattleStatusParalyzed |
                         BattleSelection::kStatusPetrified | BattleSelection::kStatusEgg | BattleSelection::kStatusKo);
    const BattleActor* def_actor = roster.Find(ctx.target);
    const u16 live_status = static_cast<u16>(def_actor != nullptr ? def_actor->ailments.mask : 0u);
    if (ctx.attacker_is_ally == ctx.target_is_ally || ctx.def_flags.examining || !out.hit || out.fainted ||
        (!ctx.def_flags.can_counter && !ctx.def_flags.reprisal_granted) || def_actor == nullptr ||
        !def_actor->vitals.Alive() || ((ctx.target_status | live_status) & kCounterBlockedStatus) != 0u) {
        return;
    }
    i32 chance = static_cast<i32>(ctx.def_flags.reprisal_pct);
    const i8 reprisal_boost = ctx.def_flags.stat_multipliers[static_cast<usize>(BattleStatIndex::Reprisal)];
    constexpr i32 kPercentScale = static_cast<i32>(internal::kPercentFull);
    chance = chance * (kPercentScale + 2 * static_cast<i32>(reprisal_boost)) / kPercentScale;
    if (ctx.target_is_ally && CombatResolver::FormationSpec(formation).double_slot0_reprisal &&
        ctx.def_comb.slot == 0u) {
        chance = std::min<i32>(static_cast<i32>(internal::kPercentFull), chance * 2);
    }
    if (!ctx.def_flags.reprisal_granted && !rng.RollPercent(chance, ctx.target_is_ally)) return;
    bool ccrit = false;
    const BattleActor* atk_actor = roster.Find(ctx.actor);
    if (!atk_actor || !atk_actor->vitals.Alive()) return;
    const u16 atk_status = static_cast<u16>(atk_actor->ailments.mask);
    const i64 cdmg =
        resolver.RollPhysicalDamage(ctx.def, ctx.atk, ctx.party_def, atk_status, false, atk_actor->combatant.guarding,
                                    formation, !ctx.target_is_ally, ctx.def_flags, ctx.atk_flags, opts, rng, ccrit);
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
        .party_def = ComputePartyDefenseAvg(
            roster, allies, def_actor.combatant.is_ally ? def_actor.stats.defense : atk_actor.stats.defense, formulas),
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

bool PreparePhysicalSkill(AttackContext& ctx, const BattleActor& caster, AbilityEffectKind effect,
                          sim::DeterministicRng& rng) {
    using enum AbilityEffectKind;
    constexpr i64 kChargeAccuracy = 30;
    constexpr u32 kRiskRoll = 3u;
    ctx.hits = 1u;
    ctx.has_death_touch = false;
    switch (effect) {
    case Risky:
        if (rng.RangeU32(0u, kRiskRoll) != 0u) return false;
        [[fallthrough]];
    case Shadowwalk:
        ctx.atk.crit_rate = internal::kPercentFull;
        ctx.atk_flags.always_hits = true;
        break;
    case MindSword:
        ctx.atk.power = ctx.atk.intelligence;
        break;
    case Kick:
    case Charge:
        ctx.atk.power = SaturatingAdd(caster.base.power, effect == Kick ? ctx.atk.agility : ctx.atk.defense);
        ctx.atk.accuracy = static_cast<f64>(std::min(internal::kPercentFull, kChargeAccuracy + ctx.atk.agility / 2));
        break;
    case Jump:
        ctx.atk.power = SaturatingMul(ctx.atk.power, rng.RangeU32(1u, 4u)) / 2;
        break;
    case Aura:
        ctx.atk.power = SaturatingMul(ctx.atk.power, 2);
        break;
    case AirRaid:
        ctx.atk.power = SaturatingAdd(ctx.atk.power, ctx.atk.power / 4);
        break;
    case Double:
        ctx.hits = 2u;
        break;
    case Triple:
        ctx.hits = 3u;
        break;
    case Combo:
        ctx.hits = std::max<u8>(1u, caster.flags.combo_hits);
        break;
    case Multistrike:
        ctx.hits = static_cast<u8>(rng.RangeU32(1u, 4u));
        break;
    case Blitz:
        ctx.hits = 2u;
        break;
    default:
        break;
    }
    return true;
}

i64 PhysicalSkillAmount(i64 amount, const Ability& skill, const BattleActor& defender) {
    using enum AbilityEffectKind;
    const auto effect = AbilityActionFor(skill.id).effect;
    switch (effect) {
    case Multistrike:
    case Blitz:
    case Dart:
    case Poison:
    case Blind:
    case Half:
    case Paralyzer:
    case Target:
        return amount / 2;
    case Snap:
        return amount / 2 + 1;
    case Quarter:
        return amount / 4;
    case Backhand:
        return std::min(amount, defender.vitals.hp - 1);
    case Demonbane:
        return defender.flags.demon_target ? SaturatingMul(amount, 2) : amount;
    case Bonebreak:
        return SaturatingMul(amount, 2);
    case Strike:
    case Aura: {
        const auto elements = static_cast<u16>(effect == Aura ? kElementHoly : skill.elements);
        if (!elements) return amount;
        const i64 pct = ElementDamagePercent(defender.affinity.resistance, elements);
        return SaturatingAdd(SaturatingMul(amount / internal::kPercentFull, pct),
                             amount % internal::kPercentFull * pct / internal::kPercentFull);
    }
    default:
        return amount;
    }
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

[[nodiscard]] i64 ScaleRestorativeItem(const BattleRoster& roster, BattlerId actor, const BattleActor& target,
                                       ItemEffectKind kind, i64 magnitude, const CombatOptions& opts) {
    if (opts.scaling != nullptr && opts.scaling->IsActive() &&
        (kind == ItemEffectKind::HealHp || kind == ItemEffectKind::HealAp || kind == ItemEffectKind::Revive)) {
        const BattleActor* user_actor = roster.Find(actor);
        sim::scaling::ItemScaleRequest req{};
        req.value = magnitude;
        req.kind = kind == ItemEffectKind::HealAp ? sim::scaling::ItemEffectKind::RestoreAp
                                                  : sim::scaling::ItemEffectKind::HealHp;
        req.user_int = user_actor != nullptr ? user_actor->stats.intelligence : 0;
        req.target_hp = target.vitals.hp;
        const i64 max_pool = kind == ItemEffectKind::HealAp ? target.stats.max_ap : target.stats.max_hp;
        req.target_max_pool = max_pool > 0 ? max_pool : magnitude;
        req.healing_int_scaling = static_cast<i32>(internal::kPercentFull);
        req.is_party = target.combatant.is_ally;
        req.party_avg_level = opts.party_avg_level;
        magnitude = std::max<i64>(1, ScaleBattleItemEffect(*opts.scaling, req));
    }
    return magnitude;
}

void ApplyHealApItem(BattleRoster& roster, BattlerId target, i64 magnitude, ActionOutcome& out) noexcept {
    if (BattleActor* actor = roster.Find(target)) {
        const i64 raised = SaturatingAdd(actor->vitals.ap, magnitude);
        actor->vitals.ap = actor->stats.max_ap > 0 ? std::min(actor->stats.max_ap, raised) : raised;
    }
    out.hit = true;
    out.healed = true;
    out.total_amount = magnitude;
    out.hits_landed = 1u;
}

// Disc loot ranks encode powers of two out of 256. Higher values are authored percentages.
void RollLoot(const Loot& loot, u32 rate, sim::DeterministicRng& rng, RewardSummary& rewards) {
    if (loot.id == 0u || rate == 0u) return;
    constexpr u32 kLastRank = 7;
    constexpr u32 kRollMask = 255;
    constexpr u32 kMaxPercentRate = static_cast<u32>(internal::kPercentFull);
    if (rate <= kLastRank) {
        const u32 exponent = rate <= 4u ? rate - 1u : std::min(8u, 2u * rate - 5u);
        if (rng.RangeU32(0u, kRollMask) >= (1u << exponent)) return;
    } else if (!rng.RollPercent(static_cast<i32>(std::min(rate, kMaxPercentRate)), true)) {
        return;
    }
    rewards.drops.emplace_back(loot.id, loot.category);
}

constexpr f64 kDefaultDropPityCeiling = 20.0;

struct DropPityStore {
    std::mutex mutex{};
    ankerl::unordered_dense::map<u64, u32> misses_by_key{};
};

[[nodiscard]] DropPityStore& GlobalDropPityStore() noexcept {
    static DropPityStore store{};
    return store;
}

[[nodiscard]] u64 DropPityKey(const sim::RulePipelineRegistry* rules, u32 enemy_id, u32 drop_item_id) noexcept {
    constexpr u64 kPrime = 0x100000001B3ULL;
    u64 h = 0xCBF29CE484222325ULL;
    h = (h ^ static_cast<u64>(reinterpret_cast<::core::uptr>(rules))) * kPrime;
    h = (h ^ static_cast<u64>(enemy_id)) * kPrime;
    h = (h ^ static_cast<u64>(drop_item_id)) * kPrime;
    return h;
}

void CollectEnemyRewards(const BattleRoster& roster, Span<const Enemy> defeated_enemies,
                         const BattleRewards& reward_rules, const sim::RulePipelineRegistry* rules,
                         sim::DeterministicRng& rng, RewardSummary& out) {
    ::core::SmallVector<const BattleActor*, kInlineBattleTeamCapacity> by_slot{};
    by_slot.resize(defeated_enemies.size(), nullptr);
    for (const auto& actor : roster.actors.Values()) {
        const auto slot = actor.combatant.slot;
        if (!actor.combatant.is_ally && slot < by_slot.size() && defeated_enemies[slot].id == actor.combatant.enemy_id)
            by_slot[slot] = &actor;
    }
    for (usize i = 0; i < defeated_enemies.size(); ++i) {
        const auto& e = defeated_enemies[i];
        const auto* actor = by_slot[i];
        if (actor && actor->combatant.escaped) continue;
        const auto reward = [actor](StrView key, i64 fallback) {
            const auto* amount = actor ? std::get_if<i64>(actor->mod_data.Find("battle.enemy", key)) : nullptr;
            return std::max<i64>(0, amount ? *amount : fallback);
        };
        const StrView enemy_tag = e.boss ? "boss" : "normal";
        const std::array<std::pair<StrView, f64>, 2u> enemy_params{{
            {"enemy_id", static_cast<f64>(e.id)},
            {"level", static_cast<f64>(e.level)},
        }};
        i64 enemy_xp = reward("xp", e.xp);
        if (rules != nullptr) {
            const auto exp_rule = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.exp"},
                                                               static_cast<f64>(enemy_xp), enemy_tag, enemy_params);
            enemy_xp = exp_rule.cancelled ? 0 : std::max<i64>(0, static_cast<i64>(std::llround(exp_rule.value)));
        }
        out.total_xp = reward_rules.exp_added({out.total_xp, enemy_xp});

        i64 enemy_zenny = reward("money", e.money);
        if (rules != nullptr) {
            const auto zenny_rule = bof3::core::EvaluateLuauRule(
                rules, ::core::StrID{"battle.zenny"}, static_cast<f64>(enemy_zenny), enemy_tag, enemy_params);
            enemy_zenny = zenny_rule.cancelled ? 0 : std::max<i64>(0, static_cast<i64>(std::llround(zenny_rule.value)));
        }
        out.total_zenny = SaturatingAdd(out.total_zenny, enemy_zenny);
        const auto zenny_cap =
            bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.zenny_limit"}, static_cast<f64>(out.total_zenny));
        if (!zenny_cap.cancelled) out.total_zenny = std::max<i64>(0, static_cast<i64>(zenny_cap.value));
        if (!actor || !actor->flags.stolen)
            RollLoot(e.steal, ::core::SaturateCast<u32>(reward("steal", e.steal.rate)), rng, out);

        const auto base_drop = static_cast<f64>(reward("drop", e.drop.rate));
        u32 current_misses = 0u;
        const u64 pity_key = DropPityKey(rules, e.id, e.drop.id);
        if (rules != nullptr && e.drop.id != 0u) {
            auto& pity_store = GlobalDropPityStore();
            std::scoped_lock lock{pity_store.mutex};
            if (const auto it = pity_store.misses_by_key.find(pity_key); it != pity_store.misses_by_key.end()) {
                current_misses = it->second;
            }
        }
        const std::array<std::pair<StrView, f64>, 3u> pity_params{{
            {"misses", static_cast<f64>(current_misses)},
            {"ceiling", kDefaultDropPityCeiling},
            {"item_id", static_cast<f64>(e.drop.id)},
        }};
        const auto pity_drop =
            bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.drop_pity"}, base_drop, enemy_tag, pity_params);
        const u32 eff_drop = ::core::SaturateCast<u32>(
            std::max<i64>(0, static_cast<i64>(std::llround(pity_drop.cancelled ? base_drop : pity_drop.value))));
        const usize drops_before = out.drops.size();
        RollLoot(e.drop, eff_drop, rng, out);
        if (rules != nullptr && e.drop.id != 0u) {
            auto& pity_store = GlobalDropPityStore();
            std::scoped_lock lock{pity_store.mutex};
            if (out.drops.size() > drops_before) {
                pity_store.misses_by_key.erase(pity_key);
            } else if (base_drop > 0.0) {
                pity_store.misses_by_key[pity_key] = current_misses + 1u;
            }
        }
    }
}

} // namespace

ActionOutcome CombatResolver::ResolveAttack(BattleRoster& roster, BattlerId actor, BattlerId target,
                                            Span<const BattlerId> allies, FormationId formation,
                                            const CombatOptions& opts, sim::DeterministicRng& rng, sim::EventBus* bus,
                                            const Ability* skill) const {
    ActionOutcome out{.executed = true};
    BattleActor* atk_actor = roster.Find(actor);
    if (!atk_actor || !atk_actor->vitals.Alive() || atk_actor->flags.fused_into_dragon || atk_actor->combatant.escaped)
        return {};
    if (opts.influence != nullptr) {
        target = ResolveInfluenceTarget(roster, *opts.influence, actor, target, false, false);
    }
    BattleActor* def_actor = roster.Find(target);
    if (!def_actor || !def_actor->vitals.Alive() || def_actor->flags.fused_into_dragon || def_actor->combatant.escaped)
        return {};

    AttackContext ctx = BuildAttackContext(roster, actor, target, *atk_actor, *def_actor, allies, m_formulas);
    if (skill && !PreparePhysicalSkill(ctx, *atk_actor, AbilityActionFor(skill->id).effect, rng)) {
        bool fainted = false;
        ApplyDamageAndEvents(roster, actor, target, 0, false, true, bus, fainted);
        return out;
    }
    const bool attacker_blind = (!skill || AbilityActionFor(skill->id).effect != AbilityEffectKind::Target) &&
                                (atk_actor->ailments.mask & kBattleStatusBlind) != 0u;
    for (u8 h = 0u; h < ctx.hits && !out.fainted; ++h) {
        if (!RollAsymmetricPhysicalHit(m_formulas.damage, ctx, attacker_blind, opts.rules, rng)) {
            bool fainted = false;
            ApplyDamageAndEvents(roster, actor, target, 0, false, true, bus, fainted);
            continue;
        }
        bool crit = false;
        i64 dmg = RollPhysicalDamage(ctx.atk, ctx.def, ctx.party_def, ctx.target_status, ctx.charging, ctx.guarding,
                                     formation, ctx.target_is_ally, ctx.atk_flags, ctx.def_flags, opts, rng, crit);
        if (skill) dmg = PhysicalSkillAmount(dmg, *skill, *def_actor);
        bool fainted = false;
        ApplyDamageAndEvents(roster, actor, target, dmg, crit, false, bus, fainted);
        out.hit = true;
        out.critical = out.critical || crit;
        out.fainted = out.fainted || fainted;
        out.total_amount = SaturatingAdd(out.total_amount, dmg);
        ++out.hits_landed;
        if (dmg > 0) {
            ApplyPhysicalHitWakeAndDeathTouch(roster, ctx, rng, bus, out);
        }
    }

    if (!skill) TryResolveCounter(*this, roster, ctx, formation, opts, rng, bus, out);
    return out;
}

ActionOutcome CombatResolver::ResolveItem(BattleRoster& roster, const GameContent* content, BattlerId actor,
                                          const CommandChoice& choice, FormationId formation, const CombatOptions& opts,
                                          sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus) {
    ActionOutcome out{.executed = true};
    const BattlerId target = choice.target.Valid() ? choice.target : actor;
    BattleActor* target_actor = roster.Find(target);
    if (!target_actor || target_actor->flags.fused_into_dragon || target_actor->combatant.escaped) return {};

    const auto resolved_item = ResolveCombatItem(content, opts, choice.action_id);
    if (!resolved_item) return {};
    const Item* item = &*resolved_item;
    const ItemEffectKind kind = ClassifyBattleItem(*item);
    const bool revive = kind == ItemEffectKind::Revive;
    if (!revive && !target_actor->vitals.Alive()) return {};
    if (revive && target_actor->vitals.Alive() && !TargetIsUndead(roster, target)) return {};
    if (!ConsumeBattleItem(inventory, item)) {
        return ActionOutcome{.executed = false};
    }
    out.item_consumed = true;

    i64 magnitude = (item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kFallbackItemMagnitude;

    if (kind == ItemEffectKind::Buff || kind == ItemEffectKind::Debuff) {
        const auto delta = ::core::SaturateCast<i16>(kind == ItemEffectKind::Buff ? magnitude : -magnitude);
        AddStatMultiplierClamped(roster, target, BattleStatIndex::Power, delta);
        (void)roster.RecomputeStats(target);
        out.hit = out.buff_applied = true;
        ++out.hits_landed;
        return out;
    }
    if (kind == ItemEffectKind::OffensiveDamage) {
        const u16 elems = static_cast<u16>(item->elements);
        ResolveOffensiveItemEffect(roster, actor, target, magnitude, elems, formation, opts, rng, bus, out);
        return out;
    }
    magnitude = ScaleRestorativeItem(roster, actor, *target_actor, kind, magnitude, opts);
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
    if (revive) target_actor->ailments.mask &= ~u32{kBattleStatusKo};
    internal::ApplyHealOrReviveEffect(roster, actor, target, magnitude, false, opts, bus, out);
    return out;
}

RewardSummary CombatResolver::AwardVictory(BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                           Span<const BattlerId> party_actors, const CombatOptions& opts,
                                           sim::DeterministicRng& rng, party::Inventory* inventory, sim::EventBus* bus,
                                           party::PartyRoster* party_roster) const {
    const BattleRewards& reward_rules = m_formulas.rewards;
    RewardSummary out{};
    CollectEnemyRewards(roster, defeated_enemies, reward_rules, opts.rules, rng, out);
    if (opts.midas_stone) out.total_zenny = SaturatingAdd(out.total_zenny, out.total_zenny / 2);

    ::core::SmallVector<BattlerId, kInlineBattleTeamCapacity> survivors{};
    survivors.reserve(party_actors.size());
    for (const BattlerId member : party_actors) {
        const BattleActor* actor = roster.Find(member);
        if (actor == nullptr) continue;
        const bool blocked = actor->flags.exp_excluded || !actor->vitals.Alive() || actor->combatant.escaped ||
                             !actor->combatant.is_ally || (actor->ailments.mask & kBattleStatusKo) != 0u;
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
        i64 next_zenny = extras::VanillaCaps{.enabled = opts.vanilla_caps}.ClampZenny(
            SaturatingAdd(inventory->currency, out.total_zenny));
        const auto zenny_limit =
            bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"bof3.zenny_limit"}, static_cast<f64>(next_zenny));
        if (!zenny_limit.cancelled) next_zenny = std::max<i64>(0, static_cast<i64>(std::llround(zenny_limit.value)));
        inventory->currency = next_zenny;
        out.zenny_deposited = true;
        for (const auto& [item_id, category] : out.drops) {
            const ::core::StrID stack_id = internal::MakeDropStackId(category, item_id);
            i64 stack_cap = party::kUnboundStackCap;
            if (opts.rules != nullptr) {
                const i64 candidate = party::StackCount(*inventory, stack_id) + 1;
                const auto stack_res = bof3::core::EvaluateLuauRule(opts.rules, ::core::StrID{"bof3.stack_limit"},
                                                                    static_cast<f64>(candidate), "drop");
                if (!stack_res.cancelled && stack_res.value >= 1.0 && stack_res.value < static_cast<f64>(candidate)) {
                    stack_cap = static_cast<i64>(std::llround(stack_res.value));
                }
            }
            if (party::AddStack(*inventory, stack_id, 1, stack_cap) > 0) ++out.drops_deposited;
        }
    }
    return out;
}

} // namespace bof3::battle
