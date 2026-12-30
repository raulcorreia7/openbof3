// [bof3:batl.overlays] Battle flow controllers (init, combat step, victory/defeat).
#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/systems/battle/round_end.hpp>
#include <bof3/systems/battle/status_fade.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace bof3::story::battle {
namespace {
constexpr i64 kDefaultBattlerAgility = 10;
constexpr u32 kPatternSlotMask = 3u;
constexpr u32 kPatternRollMax = 3u;
constexpr u32 kAttackOwnSide = 1u;
constexpr u32 kReprisal = 1u << 1;
constexpr u32 kEvade = 1u << 2;
constexpr u32 kCritical = 1u << 3;
constexpr u32 kTargetWeakest = 1u << 4;
constexpr u32 kCanCast = 1u << 5;
constexpr u32 kCanFlee = 1u << 6;
constexpr u32 kCanDefend = 1u << 7;
constexpr u8 kDefaultReprisal = 15u;
constexpr StrView kEnemyEvents = "battle.enemy";
using Actor = bof3::battle::BattleActor;
using Resolver = bof3::battle::CombatResolver;
constexpr u32 kReactionCondHpBelow = 1u;
constexpr u32 kReactionCondRoundMod = 2u;
constexpr u32 kReactionCondAllyDown = 3u;
constexpr i64 kHpPctScale = 100;
constexpr u32 kAbilityFlagAoEBit = 1u << 3u;
constexpr u32 kTargetAll = 1u << 4;

[[nodiscard]] bool IsLiving(const bof3::battle::BattleRoster& roster, BattlerId id) noexcept {
    const bof3::battle::BattleActor* actor = roster.Find(id);
    return actor != nullptr && actor->vitals.Alive() && !actor->combatant.escaped && !actor->flags.fused_into_dragon;
}

[[nodiscard]] bool AnyLiving(const bof3::battle::BattleRoster& roster, Span<const BattlerId> team) noexcept {
    return std::ranges::any_of(team, [&roster](BattlerId id) { return IsLiving(roster, id); });
}

[[nodiscard]] BattlerId FirstLiving(const bof3::battle::BattleRoster& roster, Span<const BattlerId> team) noexcept {
    for (const BattlerId id : team) {
        if (IsLiving(roster, id)) return id;
    }
    return kInvalidBattlerId;
}

[[nodiscard]] BattlerId PickWeightedPartyTarget(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                                                bof3::battle::FormationId formation,
                                                sim::DeterministicRng& rng) noexcept {
    const auto& weights = bof3::battle::CombatResolver::FormationSpec(formation).target_weights;
    if (allies.size() <= 1u) return FirstLiving(roster, allies);
    const auto weight = [&](usize slot) -> u32 {
        constexpr u32 kFallbackWeight = 4u;
        if (allies.size() == 2u) {
            constexpr u32 kTotalWeight = 16u;
            constexpr u32 kAttackLeadWeight = 12u;
            constexpr u32 kNormalLeadWeight = 9u;
            constexpr u32 kOtherLeadWeight = 8u;
            using enum bof3::battle::FormationId;
            u32 lead = kOtherLeadWeight;
            if (formation == Attack) {
                lead = kAttackLeadWeight;
            } else if (formation == Normal) {
                lead = kNormalLeadWeight;
            }
            return slot == 0u ? lead : kTotalWeight - lead;
        }
        return slot < weights.size() ? weights[slot] : kFallbackWeight;
    };
    u64 total = 0u;
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(roster, allies[i])) continue;
        total += weight(i);
    }
    if (total == 0u) return FirstLiving(roster, allies);
    u64 roll = rng.Range(0u, total - 1u);
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(roster, allies[i])) continue;
        const u32 w = weight(i);
        if (roll < w) return allies[i];
        roll -= w;
    }
    return FirstLiving(roster, allies);
}

[[nodiscard]] BattlerId PickLowestHpLiving(const bof3::battle::BattleRoster& roster,
                                           Span<const BattlerId> team) noexcept {
    BattlerId best = kInvalidBattlerId;
    i64 best_hp = std::numeric_limits<i64>::max();
    for (const BattlerId id : team) {
        const bof3::battle::BattleActor* actor = roster.Find(id);
        if (actor == nullptr || !IsLiving(roster, id)) continue;
        if (!best.Valid() || actor->vitals.hp < best_hp) {
            best_hp = actor->vitals.hp;
            best = id;
        }
    }
    return best;
}

[[nodiscard]] BattlerId PickRandomLivingAll(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, sim::DeterministicRng& rng) noexcept {
    usize living_count = 0u;
    for (const BattlerId id : allies) {
        if (IsLiving(roster, id)) ++living_count;
    }
    for (const BattlerId id : enemies) {
        if (IsLiving(roster, id)) ++living_count;
    }
    if (living_count == 0u) return kInvalidBattlerId;
    usize remaining = rng.Index(living_count);
    for (const BattlerId id : allies) {
        if (!IsLiving(roster, id)) continue;
        if (remaining == 0u) return id;
        --remaining;
    }
    for (const BattlerId id : enemies) {
        if (!IsLiving(roster, id)) continue;
        if (remaining == 0u) return id;
        --remaining;
    }
    return kInvalidBattlerId;
}

[[nodiscard]] const Ability* LookupAbility(const GameContent* content, u32 ability_id) noexcept {
    if (content == nullptr || ability_id == 0u) return nullptr;
    for (const auto& ab : content->abilities) {
        if (ab.id == ability_id) return &ab;
    }
    return nullptr;
}

[[nodiscard]] const Enemy* ResolveEnemyDef(const bof3::battle::BattleRoster& roster, BattlerId actor_id,
                                           Span<const Enemy> enemy_defs) noexcept {
    const bof3::battle::BattleActor* actor = roster.Find(actor_id);
    if (actor == nullptr || enemy_defs.empty()) return nullptr;
    if (actor->combatant.slot < enemy_defs.size()) return &enemy_defs[actor->combatant.slot];
    for (const auto& def : enemy_defs) {
        if (def.id == actor->combatant.enemy_id) return &def;
    }
    return nullptr;
}

[[nodiscard]] bool ReactionMatches(const bof3::battle::BattleRoster& roster, BattlerId actor_id,
                                   Span<const BattlerId> enemies, const Tactics& rx, u32 round_number) noexcept {
    if (rx.condition == kReactionCondHpBelow) {
        const bof3::battle::BattleActor* actor = roster.Find(actor_id);
        if (actor == nullptr || actor->stats.max_hp <= 0) return false;
        const i64 percent = std::min<i64>(rx.value, kHpPctScale);
        const i64 max_hp = actor->stats.max_hp;
        return actor->vitals.hp <= (max_hp / kHpPctScale) * percent + (max_hp % kHpPctScale) * percent / kHpPctScale;
    }
    if (rx.condition == kReactionCondRoundMod) {
        return rx.value > 0u && (round_number % rx.value) == 0u;
    }
    if (rx.condition == kReactionCondAllyDown) {
        usize living = 0u;
        for (const BattlerId id : enemies) {
            if (IsLiving(roster, id)) ++living;
        }
        return living < enemies.size();
    }
    return false;
}

// Imported encounters keep the original action pattern and a weighted move list.
// Authored encounters without that list use the simpler percentage and modulo rules.
enum class Trigger : u8 {
    Ability = 9,
    Attack,
    QuarterHP,
    HalfHP,
    FifthAP,
    Wounded,
    AllyDown,
    Alone,
    AboveHalfHP,
    AboveHalfAP,
    SecondRound,
    TenthRound,
    Outleveled,
    Blind,
    Poisoned,
    NoLoot,
    Even,
    Odd,
    Third,
    OtherRound,
    LastMember,
    MultipleMembers,
    FullTeam,
    NotAlone,
    RepeatFire,
    RepeatFrost,
    RepeatElectric,
    RepeatAttack,
    Lethal,
    Others,
    Selector
};
enum class Effect : u8 { Actions = 1, Status, Stats, Resistance, Rates, Rewards, Selector };

[[nodiscard]] i64 EventValue(const Actor& actor, StrView key, i64 fallback = 0) noexcept {
    const auto* value = std::get_if<i64>(actor.mod_data.Find(kEnemyEvents, key));
    return value != nullptr ? *value : fallback;
}

[[nodiscard]] usize LivingCount(const BattleStepContext& ctx, Span<const BattlerId> team) noexcept {
    return static_cast<usize>(std::ranges::count_if(team, [&](BattlerId id) { return IsLiving(ctx.roster, id); }));
}

[[nodiscard]] bool MatchEnemyState(const BattleStepContext& ctx, const Actor& actor, Trigger trigger) {
    constexpr i64 kQuarterDivisor = 4;
    constexpr i64 kFifthDivisor = 5;
    constexpr u32 kTenthRound = 10u;
    constexpr u32 kThirdRoundPeriod = 3u;
    const u32 round = ctx.scheduler.RoundNumber();
    switch (trigger) {
    case Trigger::QuarterHP:
        return actor.vitals.hp <= actor.stats.max_hp / kQuarterDivisor;
    case Trigger::HalfHP:
        return actor.vitals.hp <= actor.stats.max_hp / 2;
    case Trigger::AboveHalfHP:
        return actor.vitals.hp > actor.stats.max_hp / 2;
    case Trigger::FifthAP:
        return actor.vitals.ap <= actor.stats.max_ap / kFifthDivisor;
    case Trigger::AboveHalfAP:
        return actor.vitals.ap > actor.stats.max_ap / 2;
    case Trigger::Wounded:
        return std::ranges::any_of(ctx.enemies, [&](BattlerId id) {
            const auto* enemy = ctx.roster.Find(id);
            return IsLiving(ctx.roster, id) && enemy->vitals.hp <= enemy->stats.max_hp / kQuarterDivisor;
        });
    case Trigger::Outleveled: {
        constexpr i64 kLevelGap = 6;
        const auto* leader = ctx.allies.empty() ? nullptr : ctx.roster.Find(ctx.allies.front());
        return leader != nullptr && leader->stats.level >= SaturatingAdd(actor.stats.level, kLevelGap);
    }
    case Trigger::AllyDown:
        return LivingCount(ctx, ctx.enemies) < ctx.enemies.size();
    case Trigger::FullTeam:
        return LivingCount(ctx, ctx.enemies) == ctx.enemies.size();
    case Trigger::Alone:
        return LivingCount(ctx, ctx.enemies) == 1;
    case Trigger::NotAlone:
        return LivingCount(ctx, ctx.enemies) != 1;
    case Trigger::LastMember:
        return LivingCount(ctx, ctx.allies) == 1;
    case Trigger::MultipleMembers:
        return LivingCount(ctx, ctx.allies) != 1;
    case Trigger::SecondRound:
        return round == 2;
    case Trigger::TenthRound:
        return round == kTenthRound;
    case Trigger::Even:
        return round % 2 == 0;
    case Trigger::Odd:
        return round % 2 != 0;
    case Trigger::Third:
        return round % kThirdRoundPeriod == 0;
    case Trigger::OtherRound:
        return round % kThirdRoundPeriod != 0;
    case Trigger::Selector:
        return EventValue(actor, "selector") == 1;
    default:
        return false;
    }
}

struct EnemyHit {
    ActionKind kind{};
    u32 elements{};
    bool changed_hp{};
};

[[nodiscard]] bool MatchEnemyHit(const Actor& actor, const Enemy& def, Trigger trigger, EnemyHit hit) {
    constexpr auto kElements =
        std::to_array<u16>({kElementFire, kElementFrost, kElementElectric, kElementEarth, kElementWind, kElementHoly,
                            kElementPsionic, kElementDeath, kElementStatus});
    const auto index = static_cast<usize>(trigger);
    if (index < kElements.size()) return hit.changed_hp && (hit.elements & kElements[index]) != 0u;
    switch (trigger) {
    case Trigger::RepeatFire:
    case Trigger::RepeatFrost:
    case Trigger::RepeatElectric:
        return hit.changed_hp && (hit.elements & kElements[index - static_cast<usize>(Trigger::RepeatFire)]) != 0u;
    case Trigger::Ability:
        return hit.changed_hp && hit.kind == ActionKind::Ability;
    case Trigger::Attack:
    case Trigger::RepeatAttack:
        return hit.changed_hp && hit.kind == ActionKind::Attack;
    case Trigger::Blind:
        return (actor.ailments.mask & kBattleStatusBlind) != 0u;
    case Trigger::Poisoned:
        return (actor.ailments.mask & kBattleStatusPoisoned) != 0u;
    case Trigger::NoLoot:
        return actor.flags.stolen || EventValue(actor, "steal", def.steal.rate) == 0;
    case Trigger::Lethal:
        return hit.changed_hp && !actor.vitals.Alive();
    default:
        return false;
    }
}

[[nodiscard]] i64 ScaleTenths(i64 value, u32 tenths) noexcept {
    constexpr i64 kScale = 10;
    return SaturatingAdd(SaturatingMul(value / kScale, tenths), value % kScale * tenths / kScale);
}

void ApplyEnemyEffect(const BattleStepContext& ctx, BattlerId id, Actor& actor, const Enemy& def, const Tactics& rx) {
    constexpr u32 kFirst = 2u;
    constexpr u32 kSecond = 1u;
    constexpr u32 kSelectorMsbMask = 0x80u;
    const auto set = [&](StrView key, i64 value) { actor.mod_data.SetInt(kEnemyEvents, key, value); };
    switch (static_cast<Effect>(rx.modifier)) {
    case Effect::Actions:
        set("actions", rx.mask);
        break;
    case Effect::Status:
        actor.ailments = {};
        (void)Resolver::ApplyStatusWithExclusion(ctx.roster, id, static_cast<u16>(rx.mask));
        break;
    case Effect::Stats: {
        const auto stats =
            std::to_array<i64*>({&actor.vitals.hp, &actor.vitals.ap, &actor.base.power, &actor.base.defense,
                                 &actor.base.agility, &actor.base.intelligence, &actor.base.level});
        for (usize i = 0; i < stats.size(); ++i) {
            if ((rx.mask & (kSelectorMsbMask >> i)) != 0u) *stats[i] = ScaleTenths(*stats[i], rx.value);
        }
        (void)ctx.roster.RecomputeStats(id);
        break;
    }
    case Effect::Resistance:
        // The last selector bit addresses death resistance, skipping the status slot.
        for (usize i = 0; i <= kRankIndexPsionic; ++i) {
            if ((rx.mask & (kSelectorMsbMask >> i)) != 0u) {
                actor.affinity.resistance[i] = ::core::SaturateCast<u8>(rx.value);
            }
        }
        if ((rx.mask & 1u) != 0u) actor.affinity.resistance[kRankIndexDeath] = ::core::SaturateCast<u8>(rx.value);
        break;
    case Effect::Rates:
        if ((rx.mask & kFirst) != 0u) set("steal", rx.value);
        if ((rx.mask & kSecond) != 0u) set("drop", rx.value);
        break;
    case Effect::Rewards:
        if ((rx.mask & kFirst) != 0u) set("xp", ScaleTenths(EventValue(actor, "xp", def.xp), rx.value));
        if ((rx.mask & kSecond) != 0u) set("money", ScaleTenths(EventValue(actor, "money", def.money), rx.value));
        break;
    case Effect::Selector:
        for (BattlerId enemy : ctx.enemies) {
            if (Actor* member = ctx.roster.Find(enemy)) member->mod_data.SetInt(kEnemyEvents, "selector", rx.mask);
        }
        break;
    default:
        break;
    }
}

[[nodiscard]] bool IsHitTrigger(Trigger trigger) noexcept {
    return trigger < Trigger::QuarterHP || (trigger >= Trigger::Blind && trigger <= Trigger::NoLoot) ||
           (trigger >= Trigger::RepeatFire && trigger <= Trigger::Lethal);
}

// Hit triggers latch for the battle. State triggers rearm once their condition clears.
// The selected move list persists until another event replaces it.
void UpdateEnemyEvents(const BattleStepContext& ctx, BattlerId id, Actor& actor, const Enemy& def,
                       Opt<EnemyHit> hit = {}) {
    if (!def.tactics.skills.empty() && !def.reactions.empty()) {
        const auto* saved = std::get_if<Str>(actor.mod_data.Find(kEnemyEvents, "triggers"));
        Str triggered = saved != nullptr ? *saved : Str{};
        triggered.resize(def.reactions.size(), '0');
        for (usize i = 0; i < def.reactions.size(); ++i) {
            const auto& rx = def.reactions[i];
            const auto trigger = static_cast<Trigger>(rx.condition);
            const bool on_hit = IsHitTrigger(trigger);
            if (on_hit != hit.has_value()) continue;
            const bool repeat = trigger >= Trigger::RepeatFire && trigger <= Trigger::RepeatAttack;
            const bool others =
                trigger == Trigger::Others && std::ranges::count(triggered, '0') == (triggered[i] == '0' ? 1 : 0);
            const bool matches =
                on_hit ? MatchEnemyHit(actor, def, trigger, *hit) : others || MatchEnemyState(ctx, actor, trigger);
            if (!matches && !on_hit) triggered[i] = '0';
            if (!matches || (!repeat && triggered[i] == '1')) continue;
            if (!repeat) triggered[i] = '1';
            actor.mod_data.SetInt(kEnemyEvents, "active", static_cast<i64>(i));
            ApplyEnemyEffect(ctx, id, actor, def, rx);
        }
        if (const auto* current = std::get_if<Str>(actor.mod_data.Find(kEnemyEvents, "triggers"));
            current == nullptr || triggered != *current)
            actor.mod_data.Set(kEnemyEvents, "triggers", std::move(triggered));
    }
    const auto actions = static_cast<u32>(EventValue(actor, "actions", def.action_flags));
    actor.flags.can_counter = (actions & kReprisal) != 0u;
    if (actor.flags.can_counter && actor.flags.reprisal_pct == 0u) actor.flags.reprisal_pct = kDefaultReprisal;
    actor.flags.enemy_event_evade = (actions & kEvade) != 0u;
    constexpr f64 kEnemyCritChance = 50.0;
    actor.stats.crit_rate = (actions & kCritical) != 0u ? kEnemyCritChance : 0.0;
}

[[nodiscard]] BattlerId PickEnemyAttackTarget(const BattleStepContext& ctx, BattlerId id, u32 flags) {
    if ((flags & kAttackOwnSide) != 0u) {
        ::core::SmallVector<BattlerId, bof3::battle::kInlineBattleTeamCapacity> others{};
        for (const auto enemy : ctx.enemies) {
            if (enemy != id && IsLiving(ctx.roster, enemy)) others.push_back(enemy);
        }
        if (!others.empty()) return others[ctx.rng.Index(others.size())];
    } else if ((flags & kTargetWeakest) != 0u)
        return PickLowestHpLiving(ctx.roster, ctx.allies);
    return PickWeightedPartyTarget(ctx.roster, ctx.allies, ctx.formation, ctx.rng);
}

[[nodiscard]] CommandChoice AimEnemySkill(const BattleStepContext& ctx, BattlerId actor_id, u32 skill,
                                          const Ability* ab, bool imported, u32 flags) {
    const bool revive = ab && Resolver::Revives(*ab);
    const bool heal = ab && Resolver::TargetsOwnSide(*ab);
    BattlerId target = kInvalidBattlerId;
    if (revive) {
        for (const auto id : ctx.enemies) {
            const auto* ally = ctx.roster.Find(id);
            if (ally && !ally->combatant.escaped && !ally->vitals.Alive()) {
                target = id;
                break;
            }
        }
        if (!target.Valid()) return {};
    } else if (ab && Resolver::SelfOnly(*ab)) {
        target = actor_id;
    } else if (heal) {
        target = PickLowestHpLiving(ctx.roster, ctx.enemies);
    } else {
        target = PickEnemyAttackTarget(ctx, actor_id, flags);
    }
    return {.kind = ActionKind::Ability,
            .action_id = skill,
            .target = target,
            .target_all = ab && (ab->flags & (imported ? kTargetAll : kAbilityFlagAoEBit)) != 0u};
}

[[nodiscard]] const Tactics& ActiveTactics(const BattleStepContext& ctx, BattlerId actor_id, const Enemy& def) {
    if (!def.tactics.skills.empty()) {
        const auto index = static_cast<usize>(EventValue(*ctx.roster.Find(actor_id), "active", -1));
        return index < def.reactions.size() ? def.reactions[index] : def.tactics;
    }
    for (const auto& rx : def.reactions) {
        if (ReactionMatches(ctx.roster, actor_id, ctx.enemies, rx, ctx.scheduler.RoundNumber())) return rx;
    }
    return def.tactics;
}

[[nodiscard]] CommandChoice SelectEnemyAction(const BattleStepContext& ctx, BattlerId actor_id) {
    const Enemy* def = ResolveEnemyDef(ctx.roster, actor_id, ctx.enemy_defs);
    const Actor& actor = *ctx.roster.Find(actor_id);
    const u32 flags = def ? static_cast<u32>(EventValue(actor, "actions", def->action_flags)) : 0u;
    const auto attack = [&] {
        return CommandChoice{.kind = ActionKind::Attack, .target = PickEnemyAttackTarget(ctx, actor_id, flags)};
    };
    if (!def || actor.flags.charging ||
        (ctx.opts.influence && ctx.opts.influence->active && actor.stats.intelligence < 2))
        return attack();

    const auto& active = ActiveTactics(ctx, actor_id, *def);
    const bool imported = !def->tactics.skills.empty();
    const auto roll_action = [&] {
        return (active.pattern >> (ctx.rng.RangeU32(0, kPatternRollMax) * 2u)) & kPatternSlotMask;
    };
    if (imported && !actor.flags.signature && !actor.flags.escalate_aoe) {
        constexpr u32 kActionDefend = 1u;
        constexpr u32 kActionFlee = 2u;
        constexpr u32 kActionCast = 3u;
        const auto action = roll_action();
        if (action == kActionDefend && (flags & kCanDefend)) return {.kind = ActionKind::Defend, .target = actor_id};
        if (action == kActionFlee && (flags & kCanFlee)) return {.kind = ActionKind::Escape, .target = actor_id};
        if (action != kActionCast || !(flags & kCanCast)) return attack();
    }
    const auto& skills = !active.skills.empty() ? active.skills : def->skills;
    if (skills.empty()) return attack();
    usize slot = imported || active.pattern == 0u ? ctx.rng.Index(skills.size()) : roll_action();
    if (actor.flags.signature || actor.flags.escalate_aoe) {
        for (usize i = skills.size(); i > 0; --i) {
            const auto* candidate = LookupAbility(ctx.content, skills[i - 1]);
            if (!candidate || std::cmp_less(actor.vitals.ap, candidate->cost)) continue;
            if (actor.flags.escalate_aoe && !(candidate->flags & kTargetAll)) continue;
            slot = i - 1;
            break;
        }
    }
    if (slot >= skills.size() || skills[slot] == 0u) return attack();
    const Ability* ab = LookupAbility(ctx.content, skills[slot]);
    if (ab && (std::cmp_less(actor.vitals.ap, ab->cost) ||
               ((actor.ailments.mask & kBattleStatusSilenced) && Resolver::Silenced(*ab))))
        return attack();
    const auto command = AimEnemySkill(ctx, actor_id, skills[slot], ab, imported, flags);
    return command.kind == ActionKind::None ? attack() : command;
}

[[nodiscard]] CommandChoice FindCommittedChoice(Span<const std::pair<BattlerId, CommandChoice>> committed,
                                                BattlerId actor, Span<const BattlerId> fallback_targets) noexcept {
    for (const auto& [id, ch] : committed) {
        if (id == actor) return ch;
    }
    CommandChoice fallback{.kind = ActionKind::Attack};
    for (const BattlerId t : fallback_targets) {
        if (t.Valid()) {
            fallback.target = t;
            break;
        }
    }
    return fallback;
}

void ApplyAllyRoundEndTurn(const BattleStepContext& ctx, BattlerId id) {
    const bof3::battle::BattleActor* actor = ctx.roster.Find(id);
    if (actor == nullptr || !actor->vitals.Alive()) return;

    RoundEnd::PartyTurnInput in{};
    in.formation = static_cast<u64>(ctx.formation);
    in.character_id = actor->identity.character_id;
    in.dragon_form = actor->active_dragon.active || actor->dragon_form.active;
    in.battle_dragon_form = actor->active_dragon.active ? static_cast<u64>(actor->active_dragon.form)
                                                        : static_cast<u64>(actor->dragon_form.form_id);
    in.weapon = actor->equipment.Get(party::EquipSlot::Weapon);
    in.armor = actor->equipment.Get(party::EquipSlot::Armor);
    in.accessory_first = actor->equipment.Get(party::EquipSlot::Acc1);
    in.accessory_second = actor->equipment.Get(party::EquipSlot::Acc2);
    in.status = static_cast<u16>(actor->ailments.mask);
    in.hp = actor->vitals.hp;
    in.max_hp = actor->stats.max_hp;

    const auto td = RoundEnd::PartyTurnDefault(in);
    if (td.hp_change != 0) {
        bool fainted = false;
        bof3::battle::CombatResolver::ApplyDamageAndEvents(ctx.roster, kInvalidBattlerId, id, td.hp_change, false,
                                                           false, ctx.bus, fainted);
    }
}

void TickCombatantStatusFade(const BattleStepContext& ctx, BattlerId id) {
    // Retail parity: auto-recover only Sleep and Confusion via StatusFade::RollRecovery (|| semantics).
    (void)bof3::battle::CombatResolver::TickRoundEndStatusRecovery(ctx.roster, id, ctx.rng);
}

void TickTeamRoundEnd(const BattleStepContext& ctx, Span<const BattlerId> team, bool is_allies) {
    for (const BattlerId id : team) {
        if (!IsLiving(ctx.roster, id)) continue;
        (void)Resolver::StepRoundEndEggHatch(ctx.roster, id);
        if (Resolver::StepRoundEndBerserkCharge(ctx.roster, id, ctx.bus)) continue;
        Actor& member = *ctx.roster.Find(id);
        if (!is_allies) {
            const auto delta =
                RoundEnd::EnemyTurnDefault({static_cast<u16>(member.ailments.mask), member.stats.max_hp});
            if (delta.hp_change != 0) {
                bool fainted = false;
                Resolver::ApplyDamageAndEvents(ctx.roster, kInvalidBattlerId, id, delta.hp_change, false, false,
                                               ctx.bus, fainted);
            }
        }
        if (is_allies) {
            ApplyAllyRoundEndTurn(ctx, id);
            if (member.active_dragon.active) {
                (void)Resolver::StepDragonUpkeep(ctx.roster, id, 0, ctx.opts);
            }
        }
        if (!IsLiving(ctx.roster, id)) continue;
        if (const bof3::battle::BattleActor* actor = ctx.roster.Find(id);
            actor != nullptr && (actor->ailments.mask & kBattleStatusPoisoned) != 0u) {
            (void)bof3::battle::CombatResolver::ApplyPoisonTick(ctx.roster, id, ctx.resolver.Formulas(), ctx.bus,
                                                                ctx.opts.rules);
        }
        TickCombatantStatusFade(ctx, id);
        member.flags.turn_cancelled = false;
        member.flags.reprisal_granted = false;
        member.flags.damage_immune = false;
        member.combatant.guarding = false;
        member.combatant.observing = false;
    }
}

[[nodiscard]] BattleStepOutcome FinishRound(const BattleStepContext& ctx) {
    TickTeamRoundEnd(ctx, ctx.allies, true);
    TickTeamRoundEnd(ctx, ctx.enemies, false);

    BattleStepOutcome out{};
    out.round_finished = true;
    if (!AnyLiving(ctx.roster, ctx.enemies)) {
        out.victory = true;
        out.phase = bof3::battle::RoundPhase::Victory;
    } else if (!AnyLiving(ctx.roster, ctx.allies)) {
        out.defeat = true;
        out.phase = bof3::battle::RoundPhase::Defeat;
    } else {
        out.phase = bof3::battle::RoundPhase::CommandSelect;
    }
    ctx.scheduler.SetPhase(out.phase);
    return out;
}

void ApplyTurnOutcome(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                      Span<const BattlerId> enemies, bool escaped, BattleStepOutcome& out) noexcept {
    if (escaped) {
        out.escaped = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Escaped;
    } else if (!AnyLiving(roster, enemies)) {
        out.victory = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Victory;
    } else if (!AnyLiving(roster, allies)) {
        out.defeat = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Defeat;
    } else {
        out.phase = bof3::battle::RoundPhase::ExecuteTurn;
    }
}

} // namespace

BattleInitState BattleSetup::Initialize(bof3::battle::BattleRoster& roster, Span<const BattlerId> party_slots,
                                        const BattleInitRequest& req, bof3::battle::TurnScheduler& scheduler,
                                        sim::DeterministicRng& rng) {
    BattleEntry entry{};
    BattleInitState state{};
    state.entry_view = entry.prepare(req.field_height, req.facing_direction, req.stream_sprites);
    state.archive = entry.archive(req.scripted, req.adult_era);
    state.formation = req.formation;

    rng.SetMode(sim::RngMode::Original);
    rng.Reseed(req.rng_seed);
    scheduler.Reset(req.preemptive, req.ambush);
    scheduler.SetPhase(bof3::battle::RoundPhase::CommandSelect);
    bof3::battle::CombatResolver::ApplyFormationBonuses(roster, party_slots, req.formation);
    state.ready = entry.ready(true, true, false);
    return state;
}

void BattleRound::Begin(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                        Span<const BattlerId> enemies, Span<const std::pair<BattlerId, CommandChoice>> committed,
                        const bof3::battle::TurnOrderOptions& opts, bof3::battle::TurnScheduler& scheduler,
                        sim::DeterministicRng& rng) {
    std::vector<bof3::battle::RoundCombatantInput> inputs{};
    inputs.reserve(allies.size() + enemies.size());

    auto append_team = [&](Span<const BattlerId> team, bool is_ally) {
        for (const BattlerId id : team) {
            const bof3::battle::BattleActor* actor = roster.Find(id);
            if (actor == nullptr) continue;
            const CommandChoice ch = FindCommittedChoice(committed, id, is_ally ? enemies : allies);
            inputs.push_back(bof3::battle::RoundCombatantInput{
                .actor = id,
                .is_ally = is_ally,
                .alive = actor->vitals.Alive(),
                .escaped = actor->combatant.escaped || actor->flags.fused_into_dragon,
                .status_mask = static_cast<u16>(actor->ailments.mask),
                .level = actor->stats.level,
                .agility = actor->stats.agility > 0 ? actor->stats.agility : kDefaultBattlerAgility,
                .command_kind = ch.kind,
                .ability_type = 0u,
            });
        }
    };
    append_team(allies, true);
    append_team(enemies, false);
    scheduler.BuildRoundOrder(inputs, opts, rng);
}

namespace {

void PrepareRound(const BattleStepContext& ctx) {
    for (const BattlerId id : ctx.allies) {
        auto* member = ctx.roster.Find(id);
        if (!member) continue;
        const auto choice = FindCommittedChoice(ctx.committed, id, ctx.enemies);
        const bool available = IsLiving(ctx.roster, id) &&
                               (member->ailments.mask & TurnOrder::kPartyAbleBlocked) == 0u &&
                               !member->active_dragon.berserk && !member->flags.weretiger_active;
        member->combatant.guarding = available && choice.kind == ActionKind::Defend;
        member->flags.examining =
            available && (choice.kind == ActionKind::Examine || choice.kind == ActionKind::Observe);
        member->combatant.observing = member->flags.examining;
        member->flags.examine_target = member->flags.examining ? choice.target : kInvalidBattlerId;
    }
    for (const BattlerId id : ctx.enemies) {
        const Enemy* def = ResolveEnemyDef(ctx.roster, id, ctx.enemy_defs);
        if (def && IsLiving(ctx.roster, id)) UpdateEnemyEvents(ctx, id, *ctx.roster.Find(id), *def);
    }
}

[[nodiscard]] CommandChoice SelectTurn(const BattleStepContext& ctx, BattlerId id, Actor& actor) {
    if ((actor.ailments.mask & kBattleStatusConfused) != 0u) {
        return {.kind = ActionKind::Attack,
                .target = PickRandomLivingAll(ctx.roster, ctx.allies, ctx.enemies, ctx.rng)};
    }
    if (actor.flags.weretiger_active || actor.dragon_form.weretiger) {
        const auto target = Resolver::PickWeretigerTarget(ctx.roster, id, ctx.allies, ctx.enemies, ctx.rng);
        if (actor.flags.weretiger_turns < bof3::battle::kMaxWeretigerPartyAttackWeight) ++actor.flags.weretiger_turns;
        return {.kind = ActionKind::Attack, .target = target};
    }
    if (actor.active_dragon.active && (actor.active_dragon.berserk || !actor.active_dragon.controlled)) {
        if (actor.flags.weretiger_turns == 0u) actor.flags.weretiger_turns = 1u;
        const auto target = Resolver::PickWeretigerTarget(ctx.roster, id, ctx.allies, ctx.enemies, ctx.rng);
        if (actor.flags.weretiger_turns < bof3::battle::kMaxWeretigerPartyAttackWeight) ++actor.flags.weretiger_turns;
        return {.kind = ActionKind::Attack, .target = target};
    }
    if (!actor.combatant.is_ally) {
        auto choice = SelectEnemyAction(ctx, id);
        if (!ctx.is_scripted && choice.kind == ActionKind::Attack) {
            for (const auto& [enemy, ticket] : ctx.committed) {
                if (enemy != id) continue;
                if (ticket.kind == ActionKind::Defend || ticket.kind == ActionKind::Examine) return ticket;
                if (ticket.kind == ActionKind::Attack && IsLiving(ctx.roster, ticket.target))
                    choice.target = ticket.target;
                break;
            }
        }
        return choice;
    }
    auto choice = FindCommittedChoice(ctx.committed, id, ctx.enemies);
    if (choice.kind == ActionKind::Attack && !IsLiving(ctx.roster, choice.target))
        choice.target = FirstLiving(ctx.roster, ctx.enemies);
    return choice;
}

[[nodiscard]] u32 ActionElements(const BattleStepContext& ctx, const Actor& actor, const CommandChoice& choice) {
    if (choice.kind == ActionKind::Ability || choice.kind == ActionKind::Dragon) {
        const auto* ab = LookupAbility(ctx.content, choice.action_id);
        return ab ? ab->elements : 0u;
    }
    if (choice.kind != ActionKind::Attack || !actor.combatant.is_ally || !ctx.content) return 0u;
    const auto weapon = actor.equipment.Get(party::EquipSlot::Weapon);
    for (const auto& item : ctx.content->items) {
        if (item.id == weapon && weapon != 0u) return item.elements & ~u32{kElementDeath};
    }
    return 0u;
}

[[nodiscard]] bof3::battle::ActionOutcome ExecuteTurn(const BattleStepContext& ctx, BattlerId id, Actor& actor,
                                                      const CommandChoice& choice) {
    if (choice.kind == ActionKind::Escape && !actor.combatant.is_ally) {
        actor.combatant.escaped = true;
        actor.vitals.hp = 0;
        return {.executed = true};
    }
    if (choice.kind == ActionKind::Escape && ctx.escape_attempts < std::numeric_limits<u8>::max())
        ++ctx.escape_attempts;
    struct Watch {
        BattlerId id;
        const Enemy* def;
        i64 hp;
    };
    ::core::SmallVector<Watch, bof3::battle::kInlineBattleTeamCapacity> watched{};
    for (const auto enemy : ctx.enemies) {
        const auto* def = ResolveEnemyDef(ctx.roster, enemy, ctx.enemy_defs);
        if (def && !def->reactions.empty() && IsLiving(ctx.roster, enemy)) {
            watched.push_back({enemy, def, ctx.roster.Find(enemy)->vitals.hp});
        }
    }
    const auto result =
        ctx.resolver.ResolveAction(ctx.roster, ctx.content, id, choice, ctx.allies, ctx.enemies, ctx.formation,
                                   ctx.escape_attempts, ctx.is_scripted, ctx.opts, ctx.rng, ctx.inventory, ctx.bus);
    if (!result.executed || watched.empty()) return result;
    const auto elements = ActionElements(ctx, actor, choice);
    for (const auto& watch : watched) {
        auto& target = *ctx.roster.Find(watch.id);
        const bool changed = target.vitals.hp != watch.hp;
        if (changed || (result.hit && (choice.target_all || choice.target == watch.id))) {
            UpdateEnemyEvents(ctx, watch.id, target, *watch.def, EnemyHit{choice.kind, elements, changed});
        }
    }
    for (const auto& watch : watched) {
        if (IsLiving(ctx.roster, watch.id)) UpdateEnemyEvents(ctx, watch.id, *ctx.roster.Find(watch.id), *watch.def);
    }
    return result;
}
} // namespace

CommandChoice BattleRound::ChooseTurn(const BattleStepContext& ctx) {
    const auto* turn = ctx.scheduler.NextTurn();
    if (!turn) return {};
    auto* actor = ctx.roster.Find(turn->actor);
    if (ctx.scheduler.TurnPrepared()) return actor ? actor->command : CommandChoice{};
    if (ctx.scheduler.Cursor() == 0u && !turn->extra_turn) PrepareRound(ctx);
    ctx.scheduler.MarkPrepared();
    if (!actor) return {};
    const auto blocked = turn->is_ally ? TurnOrder::kPartyAbleBlocked : TurnOrder::kEnemyAbleBlocked;
    actor->command = {};
    if (IsLiving(ctx.roster, turn->actor) && !(actor->ailments.mask & blocked) && !actor->flags.turn_cancelled) {
        actor->command = SelectTurn(ctx, turn->actor, *actor);
    }
    return actor->command;
}

BattleStepOutcome BattleRound::Step(const BattleStepContext& ctx) {
    using Phase = bof3::battle::RoundPhase;
    const auto phase = ctx.scheduler.Phase();
    if (phase == Phase::Victory || phase == Phase::Defeat || phase == Phase::Escaped || phase == Phase::CommandSelect) {
        return {.phase = phase,
                .round_finished = true,
                .victory = phase == Phase::Victory,
                .defeat = phase == Phase::Defeat,
                .escaped = phase == Phase::Escaped};
    }
    const auto choice = ChooseTurn(ctx);
    const auto turn =
        ctx.scheduler.HasRemainingTurns() ? ctx.scheduler.PopNextTurn(ctx.bus) : ctx.scheduler.PopNextExTurn(ctx.bus);
    BattleStepOutcome out{};
    if (!turn) return FinishRound(ctx);
    out.acted_actor = turn->actor;
    Actor* actor = ctx.roster.Find(turn->actor);
    const auto blocked = turn->is_ally ? TurnOrder::kPartyAbleBlocked : TurnOrder::kEnemyAbleBlocked;
    if (actor && choice.kind != ActionKind::None && IsLiving(ctx.roster, turn->actor) &&
        (actor->ailments.mask & blocked) == 0u) {
        const auto res = ExecuteTurn(ctx, turn->actor, *actor, choice);
        out.turns_executed = res.executed ? 1u : 0u;
        out.acted_kind = res.executed && !res.silenced_blocked ? choice.kind : ActionKind::None;
        out.acted_ability_id = out.acted_kind == ActionKind::None ? 0u : choice.action_id;
        out.escape_failed = turn->is_ally && choice.kind == ActionKind::Escape && !res.escape.escaped;
        out.countered = res.countered;
        out.stolen = res.item_stolen;
        out.escaped = res.escape.escaped;
    }
    ApplyTurnOutcome(ctx.roster, ctx.allies, ctx.enemies, out.escaped, out);
    if (!out.round_finished && !ctx.scheduler.HasRemainingTurns() && !ctx.scheduler.HasExRound()) {
        const auto end = FinishRound(ctx);
        out.round_finished = true;
        out.victory = end.victory;
        out.defeat = end.defeat;
        out.phase = end.phase;
    }
    ctx.scheduler.SetPhase(out.phase);
    return out;
}

VictoryState BattleVictory::Begin(bof3::battle::BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                  Span<const BattlerId> party_actors, const bof3::battle::CombatOptions& opts,
                                  const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                  party::Inventory* inventory, sim::EventBus* bus, party::PartyRoster* party_roster) {
    VictoryState state{};
    state.step = VictoryStep::ExpSplit;
    for (const auto id : party_actors) {
        Actor* actor = roster.Find(id);
        if (!actor) continue;
        if ((actor->ailments.mask & kBattleStatusEgg) != 0u) {
            actor->vitals.hp = actor->stats.max_hp;
            actor->ailments.mask &= kBattleStatusKo;
        }
        actor->ailments.mask &= ~u32{BattleFlow::kStatusCureMask};
        actor->dragon_form.weretiger = false;
        actor->flags.weretiger_active = false;
        actor->flags.weretiger_turns = 0u;
        if (!actor->active_dragon.active) continue;
        (void)Resolver::ResolveDragon(roster, nullptr, id,
                                      {.kind = ActionKind::Dragon, .action_id = bof3::battle::kAbilityRestoreForm},
                                      party_actors, {}, bof3::battle::FormationId::Normal, opts, rng);
        if (party_roster && actor->source_character) {
            (void)party::DragonCatalog::Revert(*party_roster, *actor->source_character);
        }
    }
    // The scene grants persistent experience through GrowthService with the current Master.
    state.rewards = resolver.AwardVictory(roster, defeated_enemies, party_actors, opts, rng, inventory, bus);
    return state;
}

bool BattleVictory::Advance(VictoryState& state, bool confirm_pressed) noexcept {
    if (state.finished || !confirm_pressed) return false;
    switch (state.step) {
    case VictoryStep::ExpSplit:
        state.step = VictoryStep::LevelUp;
        return true;
    case VictoryStep::LevelUp:
        state.step = VictoryStep::ZennyAndDrops;
        return true;
    case VictoryStep::ZennyAndDrops:
        state.step = VictoryStep::ReturnToArea;
        state.finished = true;
        return true;
    case VictoryStep::ReturnToArea:
        state.finished = true;
        return false;
    }
    return false;
}

} // namespace bof3::story::battle
