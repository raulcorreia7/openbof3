#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/enemy_action_director.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/masters.hpp>

#include "battle_internal.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace bof3::scene::battle_detail {
namespace {

constexpr u32 kExamineReportTicks = 90u;
constexpr u32 kBattleMaxSpellWaitTicks = 90u;

[[nodiscard]] StrView MemberGrowthSlug(const battle::BattleRoster& roster, BattlerId member) noexcept {
    constexpr std::array<StrView, kPartySpriteSlotCount> kSlugs{"ryu", "nina", "rei", "teepo", "momo", "peco", "garr"};
    const usize slot = ResolvePartySpriteSlot(roster, member);
    return slot < kSlugs.size() ? kSlugs[slot] : StrView{"ryu"};
}

void SnapshotRoundHp(BattleScene& battle) {
    battle.round_prev_enemy_hp.assign(battle.enemies.size(), 0);
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (const auto* actor = battle.roster.Find(battle.enemies[i])) battle.round_prev_enemy_hp[i] = actor->vitals.hp;
    }
    battle.round_prev_party_hp.assign(battle.allies.size(), 0);
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (const auto* actor = battle.roster.Find(battle.allies[i])) battle.round_prev_party_hp[i] = actor->vitals.hp;
    }
}

void TryLearnObservedEnemySkill(SceneHost& host, BattleScene& battle, BattlerId caster, u32 ability_id) {
    if (ability_id == 0u) return;
    const auto* caster_actor = battle.roster.Find(caster);
    if (caster_actor == nullptr || caster_actor->combatant.is_ally) return;

    u8 difficulty = 0u;
    bool learnable = true;
    if (const GameContent* content = host.Content()) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id) {
                constexpr u32 kAbilityDifficultyShift = 4u;
                difficulty = static_cast<u8>(ab.type >> kAbilityDifficultyShift);
                if (ab.ability_flags != 0u) {
                    learnable = (ab.ability_flags & battle::kAbilityTraitLearnableMask) != 0u;
                }
                break;
            }
        }
    }

    std::vector<u32> already_known{};
    for (const BattlerId aid : battle.allies) {
        const auto* member = battle.roster.Find(aid);
        if (member == nullptr || !member->source_character.has_value()) continue;
        if (const auto* ch = host.Roster().Find(*member->source_character);
            ch != nullptr && ch->progression.HasAnySkill(ability_id)) {
            already_known.push_back(ability_id);
            break;
        }
    }

    const auto picked = battle::CombatResolver::PickSkillLearner(battle.roster, caster, ability_id, difficulty,
                                                                 learnable, kInvalidBattlerId, true, battle.allies,
                                                                 already_known, host.BattleRng());
    if (!picked.picked) return;
    const auto learned = battle::CombatResolver::LearnPendingSkills(battle.roster, battle.allies, ability_id, learnable,
                                                                    &host.Roster(), &already_known);
    if (learned.learned) {
        const auto* member = battle.roster.Find(learned.learner);
        const Str learner_name = member != nullptr ? MemberDisplayName(member->identity) : Str{"Ryu"};
        const StrView ab_name = AbilityDisplayName(host.Content(), ability_id);
        battle.banner = ab_name.empty() ? std::format("{} learned skill #{}!", learner_name, ability_id)
                                        : std::format("{} learned {}!", learner_name, ab_name);
        host.PlaySfxCue(sfx::kVictory);
    }
}

void ApplyVictoryLevelUps(SceneHost& host, BattleScene& battle) {
    battle.level_ups.clear();
    battle.roster.SyncBackToParty(host.Roster());
    const i64 total_xp = battle.end_state.rewards.total_xp;
    if (total_xp <= 0) return;

    usize living = 0u;
    for (const BattlerId aid : battle.allies) {
        if (IsAlive(battle.roster, aid)) ++living;
    }
    const i64 share = battle.end_state.rewards.xp_per_survivor > 0
                          ? battle.end_state.rewards.xp_per_survivor
                          : std::max<i64>(1, total_xp / static_cast<i64>(std::max<usize>(1u, living)));
    const party::GrowthService growth(&host.Masters());
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr || !actor->vitals.Alive() || !actor->source_character.has_value()) continue;
        const CharacterId cid = *actor->source_character;
        auto* ch = host.Roster().Find(cid);
        if (ch == nullptr) continue;
        const party::BaseAttributes prev_base = ch->base;
        const auto sum =
            growth.GrantExp(host.Roster(), host.Catalog(), cid, MemberGrowthSlug(battle.roster, aid), share);
        if (sum.levels_gained > 0) {
            (void)host.Roster().RecomputeStats(cid);
            ch->vitals.hp = ch->stats.max_hp;
            ch->vitals.ap = ch->stats.max_ap;
            actor->base = ch->base;
            actor->stats = ch->stats;
            actor->vitals = ch->vitals;
            actor->experience.total_exp = ch->progression.total_exp;
            actor->dirty_stats = false;
            battle.level_ups.push_back(BattleLevelUpEntry{
                .name = MemberDisplayName(ch->identity),
                .previous_level = sum.previous_level,
                .new_level = sum.new_level,
                .hp_gain = std::max<i64>(0, ch->base.max_hp - prev_base.max_hp),
                .ap_gain = std::max<i64>(0, ch->base.max_ap - prev_base.max_ap),
                .pwr_gain = std::max<i64>(0, ch->base.power - prev_base.power),
                .def_gain = std::max<i64>(0, ch->base.defense - prev_base.defense),
                .agl_gain = std::max<i64>(0, ch->base.agility - prev_base.agility),
                .int_gain = std::max<i64>(0, ch->base.intelligence - prev_base.intelligence),
                .unlocked_skills = {sum.unlocked_skills.begin(), sum.unlocked_skills.end()},
            });
        }
    }
}

void RevertSingleDragonActor(SceneHost& host, BattleScene& battle, BattlerId aid, battle::BattleActor& actor) {
    if (actor.source_character.has_value()) {
        if (auto* ch = host.Roster().Find(*actor.source_character)) {
            (void)party::DragonCatalog::Revert(*ch);
            actor.active_dragon = ch->active_dragon;
            actor.base = ch->base;
            actor.dirty_stats = true;
            (void)battle.roster.RecomputeStats(aid);
            return;
        }
    }
    actor.active_dragon.saved_base.ApplyTo(actor.base);
    actor.active_dragon.active = false;
    actor.active_dragon.berserk = false;
    actor.active_dragon.controlled = true;
    actor.active_dragon.ap_per_turn = 0u;
    actor.dirty_stats = true;
    (void)battle.roster.RecomputeStats(aid);
}

void StepDragonUpkeep(SceneHost& host, BattleScene& battle) {
    if (battle.dragon_ap_turns.size() < battle.allies.size()) {
        battle.dragon_ap_turns.resize(battle.allies.size());
    }
    const i32 current_round = static_cast<i32>(battle.scheduler.RoundNumber());
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        const BattlerId aid = battle.allies[i];
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr || !actor->active_dragon.active) continue;
        auto& turn_state = battle.dragon_ap_turns[i];
        if (turn_state.HasResolvedRound(current_round) ||
            extras::IsDragonFormRevertedThisRound(turn_state, current_round)) {
            continue;
        }
        const i64 base_upkeep = static_cast<i64>(actor->active_dragon.ap_per_turn);
        const auto resolved =
            extras::ResolveDragonApUpkeep(turn_state, current_round, actor->vitals.ap, base_upkeep, 0);
        if (turn_state.phase == sim::scaling::DragonApTurnPhase::Reverted) {
            RevertSingleDragonActor(host, battle, aid, *actor);
            extras::NotifyDragonFormReverted(turn_state, current_round);
            battle.banner = "Dragon form reverted!";
            continue;
        }
        actor->vitals.ap = std::max<i64>(0, actor->vitals.ap - resolved.upkeep_cost);
        if (actor->source_character.has_value()) {
            if (auto* ch = host.Roster().Find(*actor->source_character)) {
                ch->vitals.ap = actor->vitals.ap;
                ch->active_dragon = actor->active_dragon;
            }
        }
    }
}

void ApplyBattleRoundRegen(SceneHost& host, BattleScene& battle) {
    const auto& scaling = host.ScalingState();
    if (!scaling.IsActive()) return;
    const bool is_boss_enc = host.Bosses().Find(battle.encounter_id) != nullptr;
    constexpr u32 kEnemyRegenFlag = 1u << 5u;
    constexpr i32 kDefaultBattleRegenPct = 100;
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        auto* actor = battle.roster.Find(battle.enemies[i]);
        if (actor == nullptr || !actor->vitals.Alive()) continue;
        if ((battle.enemy_defs[i].action_flags & kEnemyRegenFlag) == 0u) continue;
        if (actor->vitals.hp >= actor->stats.max_hp) continue;
        sim::scaling::TurnRegenRequest req{};
        req.raw_stat = std::max<i64>(1, actor->stats.intelligence);
        req.battle_regen_percent = kDefaultBattleRegenPct;
        req.is_party = false;
        req.is_hp = true;
        req.healing = true;
        req.is_boss = is_boss_enc || battle.enemy_defs[i].boss;
        req.curve = scaling.active_curve;
        req.world_tier = scaling.dragon_tier;
        const i64 regen = extras::EvaluateScaledTurnRegen(scaling, actor->stats.max_hp, req);
        if (regen > 0) actor->vitals.hp = std::min(actor->stats.max_hp, actor->vitals.hp + regen);
    }
}

void FinalizeBattleRound(SceneHost& host, BattleScene& battle, const battle::CombatOptions& combat_opts) {
    EmitHpDeltaPopups(battle.roster, battle.enemies, battle.round_prev_enemy_hp, false, battle);
    EmitHpDeltaPopups(battle.roster, battle.allies, battle.round_prev_party_hp, true, battle);
    StepDragonUpkeep(host, battle);
    ApplyBattleRoundRegen(host, battle);

    battle.committed.clear();
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    // Ending handlers read the parts after the final hit and round recovery.
    StepBossProgram(host, battle);

    if (AllDead(battle.roster, battle.enemies) || battle.boss_ctx.retreat_triggered) {
        if (const auto* bprog = host.Bosses().Find(battle.encounter_id);
            bprog != nullptr && bprog->on_ending != nullptr) {
            battle.ending_decision = bprog->on_ending(*bprog, battle.boss_ctx, BossRules::kBattleResultVictory,
                                                      static_cast<u8>(host.ScenarioState().script_vars[0]));
        }
        battle.phase = BattlePhase::Victory;
        const bool enc_boss = host.Bosses().Find(battle.encounter_id) != nullptr;
        const std::vector<Enemy> reward_defs = extras::BuildScaledRewardDefs(
            host.ScalingState(), battle.enemy_defs, extras::ComputePartyAverageLevel(battle.roster, battle.allies),
            enc_boss, host.EnhancedSettings().exp_mult_pct, host.EnhancedSettings().currency_mult_pct);
        battle.end_state =
            story::battle::BattleVictory::Begin(battle.roster, reward_defs, battle.allies, combat_opts, battle.resolver,
                                                host.BattleRng(), &host.Inventory(), &host.Bus(), &host.Roster());
        ApplyVictoryLevelUps(host, battle);
        extras::OnBattleVictoryAchievements(host.Achievements(), battle.encounter_id, enc_boss,
                                            host.ScalingState().dragon_tier, host.TickCount());
        i64 max_lvl = 1;
        for (const BattlerId aid : battle.allies) {
            if (const auto* actor = battle.roster.Find(aid)) max_lvl = std::max(max_lvl, actor->base.level);
        }
        extras::OnPartyStateAchievements(host.Achievements(), battle.allies.size(), max_lvl, host.TickCount());
        battle.banner = battle.boss_ctx.retreat_triggered
                            ? Str{"The enemy retreated!"}
                            : std::format("Victory! +{} EXP  +{} Z", battle.end_state.rewards.total_xp,
                                          battle.end_state.rewards.total_zenny);
        host.PlayVictoryMusic();
        host.PlaySfxCue(sfx::kVictory);
    } else if (AllDead(battle.roster, battle.allies)) {
        if (const auto* bprog = host.Bosses().Find(battle.encounter_id);
            bprog != nullptr && bprog->on_ending != nullptr) {
            battle.ending_decision =
                bprog->on_ending(*bprog, battle.boss_ctx, 0u, static_cast<u8>(host.ScenarioState().script_vars[0]));
        }
        battle.phase = BattlePhase::Defeat;
        battle.banner = "Party defeated...";
    } else {
        battle.phase = BattlePhase::Command;
        battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, 0u);
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
}

void BeginNextScheduledTurn(SceneHost& host, BattleScene& battle) {
    const auto queue = battle.scheduler.Queue();
    const usize cursor = battle.scheduler.Cursor();
    if (cursor >= queue.size()) return;
    const auto& next = queue[cursor];
    battle.exec_actor = next.actor;
    battle.exec_kind = ActionKind::Attack;
    battle.exec_target =
        next.is_ally ? FirstLiving(battle.roster, battle.enemies) : FirstLiving(battle.roster, battle.allies);
    u32 action_id = 0u;
    for (const auto& [aid, ch] : battle.committed) {
        if (aid == next.actor) {
            battle.exec_kind = ch.kind;
            if (ch.target.Valid()) battle.exec_target = ch.target;
            action_id = ch.action_id;
            break;
        }
    }
    UpdateTurnActionBanner(host, battle, next, action_id);
    battle.exec_turn_ticks = EffectiveTurnDuration(battle);
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_magic.impact_fired = false;
    battle.bmagic_ctx.impact_fired = false;
    TriggerTurnActionEffects(host, battle,
                             TurnActionEffectDesc{battle.exec_actor, battle.exec_target, battle.exec_kind, action_id});
}

bool ResolveBattleImpactTick(SceneHost& host, BattleScene& battle, battle::CombatOptions& combat_opts) {
    host.Bus().FlushType<DamageDealt>();
    std::vector<DamageDealt> turn_damage{};
    const auto sub = host.Bus().Subscribe<DamageDealt>([&](const DamageDealt& ev) { turn_damage.push_back(ev); });
    const auto turn = story::battle::BattleRound::Step({
        .roster = battle.roster,
        .content = host.Content(),
        .allies = battle.allies,
        .enemies = battle.enemies,
        .committed = battle.committed,
        .formation = battle.formation,
        .escape_attempts = battle.escape_attempts,
        .is_scripted = battle.scripted,
        .opts = combat_opts,
        .scheduler = battle.scheduler,
        .resolver = battle.resolver,
        .rng = host.BattleRng(),
        .inventory = &host.Inventory(),
        .bus = &host.Bus(),
        .enemy_defs = battle.enemy_defs,
    });
    host.Bus().FlushType<DamageDealt>();
    if (!turn_damage.empty()) {
        EmitDamageEventPopups(turn_damage, battle.allies, battle.enemies, battle);
        SyncRoundPrevHp(battle.roster, battle.enemies, battle.round_prev_enemy_hp);
        SyncRoundPrevHp(battle.roster, battle.allies, battle.round_prev_party_hp);
    } else {
        EmitHpDeltaPopups(battle.roster, battle.enemies, battle.round_prev_enemy_hp, false, battle);
        EmitHpDeltaPopups(battle.roster, battle.allies, battle.round_prev_party_hp, true, battle);
    }
    if (turn.countered) {
        battle.banner = "Counter!";
        host.PlaySfxCue(sfx::kHit);
    }
    if (turn.stolen) {
        battle.banner = "Stole an item!";
        host.PlaySfxCue(sfx::kChest);
    }
    if (turn.acted_kind == ActionKind::Ability && turn.acted_ability_id != 0u) {
        TryLearnObservedEnemySkill(host, battle, turn.acted_actor, turn.acted_ability_id);
    }
    if (turn.escaped) {
        battle.phase = BattlePhase::Escaped;
        battle.action_ticks = kTurnAnimDurationTicks;
        battle.banner = "Escaped!";
        host.PlaySfxCue(sfx::kCancel);
        return true;
    }
    if (turn.escape_failed) {
        battle.banner = battle.scripted ? "Cannot escape!" : "Couldn't escape!";
        host.PlaySfxCue(sfx::kError);
    }
    if (turn.victory || turn.defeat || turn.round_finished) {
        FinalizeBattleRound(host, battle, combat_opts);
        return true;
    }
    return false;
}

} // namespace

void PerformExamineAction(SceneHost& host, BattleScene& battle, BattlerId target) {
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] != target) continue;
        const auto& def = battle.enemy_defs[i];
        i64 hp = def.hp;
        i64 max_hp = def.hp;
        if (const auto* actor = battle.roster.Find(target)) {
            hp = actor->vitals.hp;
            max_hp = actor->stats.max_hp;
        }
        battle.examine_report =
            std::format("{} LV{}  HP {}/{}  EXP {}  {}Z", def.name, def.level, hp, max_hp, def.xp, def.money);
        battle.examine_ticks = kExamineReportTicks;
        battle.banner = battle.examine_report;
        host.PlaySfxCue(sfx::kConfirm);
        return;
    }
}

void ApplyEnemyActionTickets(const SceneHost& host, BattleScene& battle) {
    const u8 preset_raw = host.EnhancedSettings().enemy_ticket_preset;
    if (preset_raw == 0u || battle.enemies.empty()) return;

    const auto preset = static_cast<battle::EnemyTicketPreset>(preset_raw);
    const battle::EnemyTicketConfig cfg = battle::ResolveTicketPresetConfig(preset);

    std::vector<u32> alive_allies{};
    alive_allies.reserve(battle.allies.size());
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (IsAlive(battle.roster, battle.allies[i])) {
            alive_allies.push_back(static_cast<u32>(i));
        }
    }

    const u32 default_target = alive_allies.empty() ? 0u : alive_allies.front();
    std::vector<battle::EnemyTicketCandidate> candidates{};
    candidates.reserve(battle.enemies.size());
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        const auto* actor = battle.roster.Find(battle.enemies[i]);
        const bool alive = actor != nullptr && actor->vitals.Alive();
        const bool confused = actor != nullptr && (actor->ailments.mask & kBattleStatusConfused) != 0u;
        candidates.push_back(battle::EnemyTicketCandidate{
            .actor_index = static_cast<u32>(i),
            .preferred_role = battle.scripted ? battle::EnemyActionRole::Scripted : battle::EnemyActionRole::Attack,
            .preferred_target = default_target,
            .active = actor != nullptr,
            .alive = alive,
            .confused = confused,
            .charging = false,
            .scripted = battle.scripted,
            .can_aoe = false,
            .can_support = false,
            .can_examine = false,
        });
    }

    battle::EnemyTicketState ticket_state{};
    ticket_state.round_index = battle.scheduler.RoundNumber();

    std::vector<battle::EnemyTicketDecision> decisions(candidates.size());
    const usize decided =
        battle::DecideEnemyRoundTickets(cfg, ticket_state, candidates, alive_allies, MutSpan{decisions});
    if (decided == 0u) return;

    battle.committed.reserve(battle.committed.size() + decided);
    for (usize i = 0u; i < decided; ++i) {
        const battle::EnemyTicketDecision& decision = decisions[i];
        if (decision.actor_index >= battle.enemies.size()) continue;
        CommandChoice choice{};
        if (decision.assigned_role == battle::EnemyActionRole::Defend) {
            choice.kind = ActionKind::Defend;
        } else if (decision.assigned_role == battle::EnemyActionRole::Examine) {
            choice.kind = ActionKind::Examine;
        } else {
            choice.kind = ActionKind::Attack;
        }
        if (decision.assigned_target < battle.allies.size()) {
            choice.target = battle.allies[decision.assigned_target];
        } else {
            choice.target = FirstLiving(battle.roster, battle.allies);
        }
        battle.committed.emplace_back(battle.enemies[decision.actor_index], choice);
    }
}

void StepExecuteBattlePhase(SceneHost& host, BattleScene& battle) {
    const battle::TurnOrderOptions order_opts{};
    battle::CombatOptions combat_opts{};
    combat_opts.vanilla_caps = host.ScalingState().vanilla_caps;
    combat_opts.scaling = &host.ScalingState();
    combat_opts.party_avg_level = extras::ComputePartyAverageLevel(battle.roster, battle.allies);

    if (!battle.round_initialized) {
        SnapshotRoundHp(battle);
        if (const auto* boss = host.Bosses().Find(battle.encounter_id); boss && boss->on_event) {
            boss->on_event(*boss, battle.boss_ctx, story::boss::BossEvent::RestartEnd, 0u, 0u);
        }
        ApplyEnemyActionTickets(host, battle);
        story::battle::BattleRound::Begin(battle.roster, battle.allies, battle.enemies, battle.committed, order_opts,
                                          battle.scheduler, host.BattleRng());
        battle.round_initialized = true;
        if (!battle.scheduler.HasRemainingTurns()) {
            FinalizeBattleRound(host, battle, combat_opts);
            return;
        }
        BeginNextScheduledTurn(host, battle);
    }

    ++battle.execute_elapsed_ticks;
    if (battle.exec_turn_ticks > 0u) --battle.exec_turn_ticks;

    const auto* program = battle.bmagic_ctx.magic_id != 0u ? host.Spells().Find(battle.bmagic_ctx.magic_id) : nullptr;
    const bool spell_active = (program != nullptr && !battle.bmagic_ctx.finished) ||
                              (!battle.active_magic.finished && battle.active_magic.magic_id != 0u);
    const u32 timeout =
        program ? std::max<u32>(kBattleMaxSpellWaitTicks, program->total_ticks) : kBattleMaxSpellWaitTicks;
    const bool capped = battle.execute_elapsed_ticks >= timeout;
    // A spell owns its impact frame. A missing or interrupted effect must still resolve its turn once.
    const bool impact = battle.bmagic_ctx.impact_fired || battle.active_magic.impact_fired ||
                        (!spell_active && battle.exec_turn_ticks <= EffectiveTurnDuration(battle) / 2u) || capped;
    if (!battle.execute_effects_triggered && impact) {
        battle.execute_effects_triggered = true;
        if (ResolveBattleImpactTick(host, battle, combat_opts)) return;
    }
    if ((battle.exec_turn_ticks == 0u && !spell_active) || capped) {
        if (capped) {
            battle.active_bmagic_prog = nullptr;
            battle.bmagic_ctx.magic_id = 0u;
            battle.bmagic_ctx.finished = true;
            battle.active_magic.finished = true;
        }
        if (battle.scheduler.HasRemainingTurns()) {
            BeginNextScheduledTurn(host, battle);
        } else {
            FinalizeBattleRound(host, battle, combat_opts);
        }
    }
}

} // namespace bof3::scene::battle_detail
