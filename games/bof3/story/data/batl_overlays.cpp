// [bof3:batl.overlays] Clean-room battle flow controllers (init, combat step, victory/defeat).
#include "batl_overlays.hpp"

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

[[nodiscard]] bool IsLiving(const entt::registry& reg, entt::entity e) noexcept {
    if (e == entt::null || !reg.valid(e)) return false;
    const auto* v = reg.try_get<party::Vitals>(e);
    return v == nullptr || v->Alive();
}

[[nodiscard]] bool AnyLiving(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    return std::ranges::any_of(team, [&reg](entt::entity e) { return IsLiving(reg, e); });
}

[[nodiscard]] entt::entity FirstLiving(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    for (const entt::entity e : team) {
        if (IsLiving(reg, e)) return e;
    }
    return team.empty() ? entt::null : team.front();
}

[[nodiscard]] entt::entity PickWeightedPartyTarget(const entt::registry& reg, Span<const entt::entity> allies,
                                                   bof3::battle::FormationId formation,
                                                   sim::DeterministicRng& rng) noexcept {
    const auto& weights = bof3::battle::CombatResolver::FormationSpec(formation).target_weights;
    u32 total = 0u;
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(reg, allies[i])) continue;
        const u32 w = i < weights.size() ? weights[i] : 4u;
        total += std::max<u32>(1u, w);
    }
    if (total == 0u) return FirstLiving(reg, allies);
    u32 roll = static_cast<u32>(rng.Range(0u, static_cast<u64>(total - 1u)));
    for (usize i = 0u; i < allies.size(); ++i) {
        if (!IsLiving(reg, allies[i])) continue;
        const u32 w = std::max<u32>(1u, i < weights.size() ? weights[i] : 4u);
        if (roll < w) return allies[i];
        roll -= w;
    }
    return FirstLiving(reg, allies);
}

[[nodiscard]] entt::entity PickLowestHpLiving(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    entt::entity best = entt::null;
    f64 best_ratio = 2.0;
    for (const entt::entity e : team) {
        if (!IsLiving(reg, e)) continue;
        const auto* v = reg.try_get<party::Vitals>(e);
        const auto* r = reg.try_get<party::ResolvedAttributes>(e);
        const f64 max_hp = static_cast<f64>(std::max<i64>(1, r != nullptr ? r->max_hp : 1));
        const f64 ratio = static_cast<f64>(v != nullptr ? v->hp : 1) / max_hp;
        if (best == entt::null || ratio < best_ratio) {
            best = e;
            best_ratio = ratio;
        }
    }
    return best;
}

[[nodiscard]] entt::entity PickRandomLivingAll(const entt::registry& reg, Span<const entt::entity> allies,
                                               Span<const entt::entity> enemies, sim::DeterministicRng& rng) noexcept {
    std::vector<entt::entity> pool{};
    pool.reserve(allies.size() + enemies.size());
    for (const entt::entity e : allies) {
        if (IsLiving(reg, e)) pool.push_back(e);
    }
    for (const entt::entity e : enemies) {
        if (IsLiving(reg, e)) pool.push_back(e);
    }
    if (pool.empty()) return entt::null;
    const auto idx = static_cast<usize>(rng.Range(0u, static_cast<u64>(pool.size() - 1u)));
    return pool[idx];
}

[[nodiscard]] const Ability* LookupAbility(const GameContent* content, u32 ability_id) noexcept {
    if (content == nullptr || ability_id == 0u) return nullptr;
    for (const auto& ab : content->abilities) {
        if (ab.id == ability_id) return &ab;
    }
    return nullptr;
}

[[nodiscard]] const Enemy* ResolveEnemyDef(const entt::registry& reg, entt::entity actor,
                                           Span<const Enemy> enemy_defs) noexcept {
    const auto* comb = reg.try_get<Combatant>(actor);
    if (comb == nullptr || enemy_defs.empty()) return nullptr;
    if (comb->slot < enemy_defs.size()) return &enemy_defs[comb->slot];
    for (const auto& def : enemy_defs) {
        if (def.id == comb->enemy_id) return &def;
    }
    return nullptr;
}

[[nodiscard]] bool ReactionMatches(const entt::registry& reg, entt::entity actor, Span<const entt::entity> enemies,
                                   const Tactics& rx, u32 round_number) noexcept {
    if (rx.condition == kReactionCondHpBelow) {
        const auto* v = reg.try_get<party::Vitals>(actor);
        const auto* r = reg.try_get<party::ResolvedAttributes>(actor);
        if (v == nullptr || r == nullptr || r->max_hp <= 0) return false;
        return (v->hp * kHpPctScale) <= (r->max_hp * static_cast<i64>(rx.value));
    }
    if (rx.condition == kReactionCondRoundMod) {
        return rx.value > 0u && (round_number % rx.value) == 0u;
    }
    if (rx.condition == kReactionCondAllyDown) {
        usize living = 0u;
        for (const entt::entity e : enemies) {
            if (IsLiving(reg, e)) ++living;
        }
        return living < enemies.size();
    }
    return false;
}

[[nodiscard]] CommandChoice SelectEnemyAction(const BatlSubStepContext& ctx, entt::entity actor) noexcept {
    CommandChoice fallback{
        .kind = ActionKind::Attack,
        .target = PickWeightedPartyTarget(ctx.reg, ctx.allies, ctx.formation, ctx.rng),
    };
    const Enemy* def = ResolveEnemyDef(ctx.reg, actor, ctx.enemy_defs);
    if (def == nullptr) return fallback;

    const Tactics* active = &def->tactics;
    for (const auto& rx : def->reactions) {
        if (ReactionMatches(ctx.reg, actor, ctx.enemies, rx, ctx.scheduler.RoundNumber())) {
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
    if (const auto* vit = ctx.reg.try_get<party::Vitals>(actor);
        vit != nullptr && ab != nullptr && std::cmp_less(vit->ap, ab->cost)) {
        return fallback;
    }
    const bool is_heal =
        ab != nullptr && ((ab->flags & (kAbilityFlagHealBit | kAbilityFlagReviveBit)) != 0u || ab->type == 1u);
    const bool is_aoe = ab != nullptr && (ab->flags & kAbilityFlagAoEBit) != 0u;
    return CommandChoice{
        .kind = ActionKind::Ability,
        .action_id = skill_id,
        .target = is_heal ? PickLowestHpLiving(ctx.reg, ctx.enemies) : fallback.target,
        .target_all = is_aoe,
    };
}

[[nodiscard]] CommandChoice FindCommittedChoice(Span<const std::pair<entt::entity, CommandChoice>> committed,
                                                entt::entity actor,
                                                Span<const entt::entity> fallback_targets) noexcept {
    for (const auto& [e, ch] : committed) {
        if (e == actor) return ch;
    }
    CommandChoice fallback{.kind = ActionKind::Attack};
    for (const entt::entity t : fallback_targets) {
        if (t != entt::null) {
            fallback.target = t;
            break;
        }
    }
    return fallback;
}

void ApplyAllyRoundEndTurn(const BatlSubStepContext& ctx, entt::entity e) {
    if (!IsLiving(ctx.reg, e)) return;
    const auto* v = ctx.reg.try_get<party::Vitals>(e);
    const auto* r = ctx.reg.try_get<party::ResolvedAttributes>(e);
    if (v == nullptr || r == nullptr) return;
    const auto* id = ctx.reg.try_get<CharacterIdentity>(e);
    const auto* dstate = ctx.reg.try_get<party::ActiveDragonState>(e);
    const auto* equip = ctx.reg.try_get<party::EquipmentLoadout>(e);
    const auto* st = ctx.reg.try_get<StatusAilments>(e);

    RoundEnd::PartyTurnInput in{};
    in.formation = static_cast<u64>(ctx.formation);
    in.character_id = id != nullptr ? id->character_id : 0u;
    in.dragon_form = dstate != nullptr && dstate->active;
    in.battle_dragon_form = dstate != nullptr ? static_cast<u64>(dstate->form) : 0u;
    if (equip != nullptr) {
        in.weapon = equip->Get(party::EquipSlot::Weapon);
        in.armor = equip->Get(party::EquipSlot::Armor);
        in.accessory_first = equip->Get(party::EquipSlot::Acc1);
        in.accessory_second = equip->Get(party::EquipSlot::Acc2);
    }
    in.status = static_cast<u16>(st != nullptr ? st->mask : 0u);
    in.hp = v->hp;
    in.max_hp = r->max_hp;

    const auto td = RoundEnd::PartyTurnDefault(in);
    if (td.hp_change != 0) {
        bool fainted = false;
        bof3::battle::CombatResolver::ApplyDamageAndEvents(ctx.reg, entt::null, e, td.hp_change, false, false, ctx.bus,
                                                           fainted);
    }
}

void TickCombatantStatusFade(const BatlSubStepContext& ctx, entt::entity e) {
    if (!IsLiving(ctx.reg, e)) return;
    auto* st = ctx.reg.try_get<StatusAilments>(e);
    if (st == nullptr || st->mask == 0u) return;
    const auto* aff = ctx.reg.try_get<ElementalAffinity>(e);
    const u32 resist = aff != nullptr ? aff->resistance[kStatusResistIndex] : kDefaultElementRank;
    constexpr StatusFade kFadeRules{};
    for (const u16 bit : kRecoverableStatuses) {
        if ((st->mask & bit) == 0u) continue;
        const auto slot = static_cast<usize>(std::countr_zero(static_cast<u32>(bit)));
        if (slot >= StatusAilments::kSlotCount) continue;
        const u8 counter = st->turns[slot];
        const i32 chance_roll = static_cast<i32>(ctx.rng.Range(0u, kStatusChanceRollMax));
        const i32 resist_roll = static_cast<i32>(ctx.rng.Range(0u, kStatusSuccessRollMax));
        const bool recovered =
            kFadeRules.ChancePasses(counter, chance_roll) && kFadeRules.RecoveryPasses(resist, resist_roll);
        const auto rec = RoundEnd::RecoverStatusDefault(static_cast<u16>(st->mask), counter, bit, recovered);
        st->mask = rec.status;
        st->turns[slot] = rec.counter;
    }
}

void TickTeamRoundEnd(const BatlSubStepContext& ctx, Span<const entt::entity> team, bool is_allies) {
    for (const entt::entity e : team) {
        if (e == entt::null || !ctx.reg.valid(e)) continue;
        if (is_allies) ApplyAllyRoundEndTurn(ctx, e);
        if (!IsLiving(ctx.reg, e)) continue;
        if (const auto* st = ctx.reg.try_get<StatusAilments>(e);
            st != nullptr && (st->mask & kBattleStatusPoisoned) != 0u) {
            (void)bof3::battle::CombatResolver::ApplyPoisonTick(ctx.reg, e, ctx.bus);
        }
        TickCombatantStatusFade(ctx, e);
        if (auto* comb = ctx.reg.try_get<Combatant>(e)) {
            comb->guarding = false;
            comb->observing = false;
        }
    }
}

[[nodiscard]] BatlSubOutcome FinishRound(const BatlSubStepContext& ctx) {
    TickTeamRoundEnd(ctx, ctx.allies, true);
    TickTeamRoundEnd(ctx, ctx.enemies, false);

    BatlSubOutcome out{};
    out.round_finished = true;
    if (!AnyLiving(ctx.reg, ctx.enemies)) {
        out.victory = true;
        out.phase = bof3::battle::RoundPhase::Victory;
    } else if (!AnyLiving(ctx.reg, ctx.allies)) {
        out.defeat = true;
        out.phase = bof3::battle::RoundPhase::Defeat;
    } else {
        out.phase = bof3::battle::RoundPhase::CommandSelect;
    }
    ctx.scheduler.SetPhase(out.phase);
    return out;
}

void ApplyTurnOutcome(const entt::registry& reg, Span<const entt::entity> allies, Span<const entt::entity> enemies,
                      bool escaped, BatlSubOutcome& out) noexcept {
    if (escaped) {
        out.escaped = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Escaped;
    } else if (!AnyLiving(reg, enemies)) {
        out.victory = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Victory;
    } else if (!AnyLiving(reg, allies)) {
        out.defeat = true;
        out.round_finished = true;
        out.phase = bof3::battle::RoundPhase::Defeat;
    } else {
        out.phase = bof3::battle::RoundPhase::ExecuteTurn;
    }
}

} // namespace

BatlIniState BatlIniOverlay::Initialize(entt::registry& reg, Span<const entt::entity> party_slots,
                                        const BatlIniRequest& req, bof3::battle::TurnScheduler& scheduler,
                                        sim::DeterministicRng& rng) {
    BattleEntry entry{};
    BatlIniState state{};
    state.entry_view = entry.prepare(req.field_height, req.facing_direction, req.stream_sprites);
    state.archive = entry.archive(req.scripted, req.adult_era);
    state.formation = req.formation;

    rng.SetMode(sim::RngMode::Original);
    rng.Reseed(req.rng_seed);
    scheduler.Reset(req.preemptive, req.ambush);
    scheduler.SetPhase(bof3::battle::RoundPhase::CommandSelect);
    bof3::battle::CombatResolver::ApplyFormationBonuses(reg, party_slots, req.formation);
    state.ready = entry.ready(true, true, false);
    return state;
}

void BatlSubOverlay::BeginRound(const entt::registry& reg, Span<const entt::entity> allies,
                                Span<const entt::entity> enemies,
                                Span<const std::pair<entt::entity, CommandChoice>> committed,
                                const bof3::battle::TurnOrderOptions& opts, bof3::battle::TurnScheduler& scheduler,
                                sim::DeterministicRng& rng) {
    std::vector<bof3::battle::RoundCombatantInput> inputs{};
    inputs.reserve(allies.size() + enemies.size());

    auto append_team = [&](Span<const entt::entity> team, bool is_ally) {
        for (const entt::entity e : team) {
            if (e == entt::null || !reg.valid(e)) continue;
            const auto* v = reg.try_get<party::Vitals>(e);
            const auto* r = reg.try_get<party::ResolvedAttributes>(e);
            const auto* st = reg.try_get<StatusAilments>(e);
            const CommandChoice ch = FindCommittedChoice(committed, e, is_ally ? enemies : allies);
            inputs.push_back(bof3::battle::RoundCombatantInput{
                .entity = e,
                .is_ally = is_ally,
                .alive = v == nullptr || v->Alive(),
                .escaped = false,
                .status_mask = static_cast<u16>(st != nullptr ? st->mask : 0u),
                .level = r != nullptr ? r->level : 1,
                .agility = r != nullptr ? r->agility : kDefaultBattlerAgility,
                .command_kind = ch.kind,
                .ability_type = 0u,
            });
        }
    };
    append_team(allies, true);
    append_team(enemies, false);
    scheduler.BuildRoundOrder(inputs, opts, rng);
}

BatlSubOutcome BatlSubOverlay::StepTurn(const BatlSubStepContext& ctx) {
    const Opt<bof3::battle::ScheduledTurn> turn = ctx.scheduler.PopNextTurn(ctx.bus);
    if (!turn.has_value()) {
        return FinishRound(ctx);
    }

    BatlSubOutcome out{};
    out.acted_actor = turn->actor;
    const auto* v = ctx.reg.try_get<party::Vitals>(turn->actor);
    if (v != nullptr && !v->Alive()) {
        out.phase = ctx.scheduler.Phase();
        return out;
    }

    const auto* st = ctx.reg.try_get<StatusAilments>(turn->actor);
    const u32 mask = st != nullptr ? st->mask : 0u;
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
        choice.target = PickRandomLivingAll(ctx.reg, ctx.allies, ctx.enemies, ctx.rng);
    }
    if (choice.kind == ActionKind::Escape && turn->is_ally) ++ctx.escape_attempts;

    const bof3::battle::ActionOutcome res =
        ctx.resolver.ResolveAction(ctx.reg, ctx.content, turn->actor, choice, ctx.allies, ctx.enemies, ctx.formation,
                                   ctx.escape_attempts, ctx.is_scripted, ctx.opts, ctx.rng, ctx.inventory, ctx.bus);
    out.turns_executed = res.executed ? 1u : 0u;
    out.acted_kind = choice.kind;
    out.acted_ability_id = choice.action_id;
    out.escape_failed = (choice.kind == ActionKind::Escape && !res.escape.escaped);
    out.countered = res.countered;
    out.stolen = res.item_stolen;
    ApplyTurnOutcome(ctx.reg, ctx.allies, ctx.enemies, res.escape.escaped, out);
    ctx.scheduler.SetPhase(out.phase);
    return out;
}

BatlSubOutcome BatlSubOverlay::StepTurn(entt::registry& reg, const GameContent* content,
                                        Span<const entt::entity> allies, Span<const entt::entity> enemies,
                                        Span<const std::pair<entt::entity, CommandChoice>> committed,
                                        bof3::battle::FormationId formation, u8& escape_attempts, bool is_scripted,
                                        const bof3::battle::CombatOptions& opts, bof3::battle::TurnScheduler& scheduler,
                                        const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                        party::Inventory* inventory, sim::EventBus* bus, Span<const Enemy> enemy_defs) {
    return StepTurn(BatlSubStepContext{
        .reg = reg,
        .content = content,
        .allies = allies,
        .enemies = enemies,
        .committed = committed,
        .formation = formation,
        .escape_attempts = escape_attempts,
        .is_scripted = is_scripted,
        .opts = opts,
        .scheduler = scheduler,
        .resolver = resolver,
        .rng = rng,
        .inventory = inventory,
        .bus = bus,
        .enemy_defs = enemy_defs,
    });
}

BatlEndState BatlEndOverlay::BeginVictory(entt::registry& reg, Span<const Enemy> defeated_enemies,
                                          Span<const entt::entity> party_entities,
                                          const bof3::battle::CombatOptions& opts,
                                          const bof3::battle::CombatResolver& resolver, sim::DeterministicRng& rng,
                                          party::Inventory* inventory, sim::EventBus* bus) {
    BatlEndState state{};
    state.step = BatlEndStep::ExpSplit;
    state.rewards = resolver.AwardVictory(reg, defeated_enemies, party_entities, opts, rng, inventory, bus);
    return state;
}

bool BatlEndOverlay::AdvanceStep(BatlEndState& state, bool confirm_pressed) noexcept {
    if (state.finished || !confirm_pressed) return false;
    switch (state.step) {
    case BatlEndStep::ExpSplit:
        state.step = BatlEndStep::LevelUp;
        return true;
    case BatlEndStep::LevelUp:
        state.step = BatlEndStep::ZennyAndDrops;
        return true;
    case BatlEndStep::ZennyAndDrops:
        state.step = BatlEndStep::ReturnToArea;
        state.finished = true;
        return true;
    case BatlEndStep::ReturnToArea:
        state.finished = true;
        return false;
    }
    return false;
}

} // namespace bof3::story::battle
