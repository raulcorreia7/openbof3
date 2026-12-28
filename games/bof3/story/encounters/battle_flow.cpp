// [bof3:batl.overlays] Battle flow controllers (init, combat step, victory/defeat).
// Source: bof3-decomp src/overlays/battle/battle/03/, src/overlays/battle/batl_end/00/,
// src/overlays/battle/batl_ovr/00/
#include <bof3/story/encounters/battle_flow.hpp>
#include <bof3/systems/battle/round_end.hpp>
#include <bof3/systems/battle/status_fade.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/equipment.hpp>

#include <algorithm>
#include <array>
#include <bit>

namespace bof3::story::battle {
namespace {
constexpr i64 kDefaultBattlerAgility = 10;
constexpr u32 kPatternSlotMask = 3u;
constexpr u32 kPatternRollMax = 3u;
constexpr u32 kReactionCondHpBelow = 1u;
constexpr u32 kReactionCondRoundMod = 2u;
constexpr u32 kReactionCondAllyDown = 3u;
constexpr i64 kHpPctScale = 100;
constexpr u32 kAbilityFlagHealBit = 1u << 0u;
constexpr u32 kAbilityFlagReviveBit = 1u << 1u;
constexpr u32 kAbilityFlagAoEBit = 1u << 3u;
constexpr usize kStatusResistIndex = 6u;
constexpr u64 kStatusChanceRollMax = 99u;
constexpr u64 kStatusSuccessRollMax = 9999u;

constexpr std::array<u16, 4> kRecoverableStatuses{{
    kBattleStatusSleeping,
    kBattleStatusConfused,
    kBattleStatusBlind,
    kBattleStatusParalyzed,
}};

[[nodiscard]] bool IsLiving(const bof3::battle::BattleRoster& roster, BattlerId id) noexcept {
    const bof3::battle::BattleActor* actor = roster.Find(id);
    return actor != nullptr && actor->vitals.Alive();
}

[[nodiscard]] bool AnyLiving(const bof3::battle::BattleRoster& roster, Span<const BattlerId> team) noexcept {
    return std::ranges::any_of(team, [&roster](BattlerId id) { return IsLiving(roster, id); });
}

[[nodiscard]] BattlerId FirstLiving(const bof3::battle::BattleRoster& roster, Span<const BattlerId> team) noexcept {
    for (const BattlerId id : team) {
        if (IsLiving(roster, id)) return id;
    }
    return team.empty() ? kInvalidBattlerId : team.front();
}

[[nodiscard]] BattlerId PickWeightedPartyTarget(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                                                bof3::battle::FormationId formation,
                                                sim::DeterministicRng& rng) noexcept {
    const auto& weights = bof3::battle::CombatResolver::FormationSpec(formation).target_weights;
    u32 total = 0u;
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(roster, allies[i])) continue;
        const u32 w = i < weights.size() ? weights[i] : 4u;
        total += std::max<u32>(1u, w);
    }
    if (total == 0u) return FirstLiving(roster, allies);
    u32 roll = rng.RangeU32(0u, total - 1u);
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(roster, allies[i])) continue;
        const u32 w = std::max<u32>(1u, i < weights.size() ? weights[i] : 4u);
        if (roll < w) return allies[i];
        roll -= w;
    }
    return FirstLiving(roster, allies);
}

[[nodiscard]] BattlerId PickLowestHpLiving(const bof3::battle::BattleRoster& roster,
                                           Span<const BattlerId> team) noexcept {
    BattlerId best = kInvalidBattlerId;
    f64 best_ratio = 2.0;
    for (const BattlerId id : team) {
        const bof3::battle::BattleActor* actor = roster.Find(id);
        if (actor == nullptr || !actor->vitals.Alive()) continue;
        const f64 max_hp = static_cast<f64>(std::max<i64>(1, actor->stats.max_hp));
        const f64 ratio = static_cast<f64>(actor->vitals.hp) / max_hp;
        if (!best.Valid() || ratio < best_ratio) {
            best = id;
            best_ratio = ratio;
        }
    }
    return best;
}

[[nodiscard]] BattlerId PickRandomLivingAll(const bof3::battle::BattleRoster& roster, Span<const BattlerId> allies,
                                            Span<const BattlerId> enemies, sim::DeterministicRng& rng) noexcept {
    std::vector<BattlerId> pool{};
    pool.reserve(allies.size() + enemies.size());
    for (const BattlerId id : allies) {
        if (IsLiving(roster, id)) pool.push_back(id);
    }
    for (const BattlerId id : enemies) {
        if (IsLiving(roster, id)) pool.push_back(id);
    }
    if (pool.empty()) return kInvalidBattlerId;
    const auto idx = rng.Index(pool.size());
    return pool[idx];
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
        return (actor->vitals.hp * kHpPctScale) <= (actor->stats.max_hp * static_cast<i64>(rx.value));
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

[[nodiscard]] CommandChoice SelectEnemyAction(const BattleStepContext& ctx, BattlerId actor_id) noexcept {
    CommandChoice fallback{
        .kind = ActionKind::Attack,
        .target = PickWeightedPartyTarget(ctx.roster, ctx.allies, ctx.formation, ctx.rng),
    };
    const Enemy* def = ResolveEnemyDef(ctx.roster, actor_id, ctx.enemy_defs);
    if (def == nullptr) return fallback;

    const Tactics* active = &def->tactics;
    for (const auto& rx : def->reactions) {
        if (ReactionMatches(ctx.roster, actor_id, ctx.enemies, rx, ctx.scheduler.RoundNumber())) {
            active = &rx;
            break;
        }
    }

    const Span<const u32> skill_pool =
        !active->skills.empty() ? Span<const u32>{active->skills} : Span<const u32>{def->skills};
    if (skill_pool.empty()) return fallback;

    const u32 roll = static_cast<u32>(ctx.rng.Range(0u, kPatternRollMax));
    const u32 slot = active->pattern != 0u
                         ? ((active->pattern >> (roll * 2u)) & kPatternSlotMask)
                         : static_cast<u32>(ctx.rng.Range(0u, static_cast<u64>(skill_pool.size() - 1u)));
    const u32 skill_id = slot < skill_pool.size() ? skill_pool[slot] : 0u;
    if (skill_id == 0u) return fallback;

    const Ability* ab = LookupAbility(ctx.content, skill_id);
    if (const bof3::battle::BattleActor* actor = ctx.roster.Find(actor_id);
        actor != nullptr && ab != nullptr && std::cmp_less(actor->vitals.ap, ab->cost)) {
        return fallback;
    }
    const bool is_heal =
        ab != nullptr && ((ab->flags & (kAbilityFlagHealBit | kAbilityFlagReviveBit)) != 0u || ab->type == 1u);
    const bool is_aoe = ab != nullptr && (ab->flags & kAbilityFlagAoEBit) != 0u;
    return CommandChoice{
        .kind = ActionKind::Ability,
        .action_id = skill_id,
        .target = is_heal ? PickLowestHpLiving(ctx.roster, ctx.enemies) : fallback.target,
        .target_all = is_aoe,
    };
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
    bof3::battle::BattleActor* actor = ctx.roster.Find(id);
    if (actor == nullptr || !actor->vitals.Alive() || actor->ailments.mask == 0u) return;
    const u32 resist = actor->affinity.resistance[kStatusResistIndex];
    constexpr StatusFade kFadeRules{};
    for (const u16 bit : kRecoverableStatuses) {
        if ((actor->ailments.mask & bit) == 0u) continue;
        const auto slot = static_cast<usize>(std::countr_zero(static_cast<u32>(bit)));
        if (slot >= StatusAilments::kSlotCount) continue;
        const u8 counter = actor->ailments.turns[slot];
        const i32 chance_roll = static_cast<i32>(ctx.rng.Range(0u, kStatusChanceRollMax));
        const i32 resist_roll = static_cast<i32>(ctx.rng.Range(0u, kStatusSuccessRollMax));
        const bool recovered =
            kFadeRules.ChancePasses(counter, chance_roll) && kFadeRules.RecoveryPasses(resist, resist_roll);
        const auto rec =
            RoundEnd::RecoverStatusDefault(static_cast<u16>(actor->ailments.mask), counter, bit, recovered);
        actor->ailments.mask = rec.status;
        actor->ailments.turns[slot] = rec.counter;
    }
}

void TickTeamRoundEnd(const BattleStepContext& ctx, Span<const BattlerId> team, bool is_allies) {
    for (const BattlerId id : team) {
        if (!ctx.roster.Contains(id)) continue;
        if (is_allies) ApplyAllyRoundEndTurn(ctx, id);
        if (!IsLiving(ctx.roster, id)) continue;
        if (const bof3::battle::BattleActor* actor = ctx.roster.Find(id);
            actor != nullptr && (actor->ailments.mask & kBattleStatusPoisoned) != 0u) {
            (void)bof3::battle::CombatResolver::ApplyPoisonTick(ctx.roster, id, ctx.resolver.Formulas(), ctx.bus);
        }
        TickCombatantStatusFade(ctx, id);
        if (bof3::battle::BattleActor* actor = ctx.roster.Find(id)) {
            actor->combatant.guarding = false;
            actor->combatant.observing = false;
        }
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
                .escaped = actor->combatant.escaped,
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

BattleStepOutcome BattleRound::Step(const BattleStepContext& ctx) {
    const Opt<bof3::battle::ScheduledTurn> turn = ctx.scheduler.PopNextTurn(ctx.bus);
    if (!turn.has_value()) {
        return FinishRound(ctx);
    }

    BattleStepOutcome out{};
    out.acted_actor = turn->actor;
    const bof3::battle::BattleActor* actor = ctx.roster.Find(turn->actor);
    if (actor == nullptr || !actor->vitals.Alive()) {
        out.phase = ctx.scheduler.Phase();
        return out;
    }

    const u32 mask = actor->ailments.mask;
    if ((mask & (kBattleStatusSleeping | kBattleStatusParalyzed)) != 0u) {
        out.phase = ctx.scheduler.Phase();
        return out;
    }

    CommandChoice choice = turn->is_ally ? FindCommittedChoice(ctx.committed, turn->actor, ctx.enemies)
                                         : SelectEnemyAction(ctx, turn->actor);
    if ((mask & kBattleStatusConfused) != 0u) {
        choice.kind = ActionKind::Attack;
        choice.action_id = 0u;
        choice.target_all = false;
        choice.target = PickRandomLivingAll(ctx.roster, ctx.allies, ctx.enemies, ctx.rng);
    }
    if (choice.kind == ActionKind::Escape && turn->is_ally) ++ctx.escape_attempts;

    const bof3::battle::ActionOutcome res =
        ctx.resolver.ResolveAction(ctx.roster, ctx.content, turn->actor, choice, ctx.allies, ctx.enemies, ctx.formation,
                                   ctx.escape_attempts, ctx.is_scripted, ctx.opts, ctx.rng, ctx.inventory, ctx.bus);
    out.turns_executed = res.executed ? 1u : 0u;
    out.acted_kind = choice.kind;
    out.acted_ability_id = choice.action_id;
    out.escape_failed = (choice.kind == ActionKind::Escape && !res.escape.escaped);
    out.countered = res.countered;
    out.stolen = res.item_stolen;
    ApplyTurnOutcome(ctx.roster, ctx.allies, ctx.enemies, res.escape.escaped, out);
    ctx.scheduler.SetPhase(out.phase);
    return out;
}

VictoryState BattleVictory::Begin(bof3::battle::BattleRoster& roster, Span<const Enemy> defeated_enemies,
                                  Span<const BattlerId> party_actors, const bof3::battle::CombatOptions& opts,
                                  const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                  party::Inventory* inventory, sim::EventBus* bus, party::PartyRoster* party_roster) {
    VictoryState state{};
    state.step = VictoryStep::ExpSplit;
    state.rewards =
        resolver.AwardVictory(roster, defeated_enemies, party_actors, opts, rng, inventory, bus, party_roster);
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
