#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/enemy_action_director.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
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
    bool learnable = false;
    if (const GameContent* content = host.Content()) {
        for (const auto& ab : content->abilities) {
            if (ab.id == ability_id) {
                constexpr u32 kAbilityDifficultyShift = 4u;
                difficulty = static_cast<u8>(ab.type >> kAbilityDifficultyShift);
                learnable = (ab.ability_flags & battle::kAbilityTraitLearnableMask) != 0u;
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

    const auto picked = battle::CombatResolver::PickSkillLearner(
        battle.roster, caster, ability_id, difficulty, learnable, caster_actor->command.target,
        caster_actor->command.target_all, battle.allies, already_known, host.BattleRng());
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
    const i64 share = battle.end_state.rewards.xp_per_survivor;
    if (share <= 0) return;
    const party::GrowthService growth(&host.Masters());
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr || !actor->vitals.Alive() || actor->flags.exp_excluded || actor->combatant.escaped ||
            (actor->ailments.mask & kBattleStatusKo) || !actor->source_character.has_value())
            continue;
        const CharacterId cid = *actor->source_character;
        auto* ch = host.Roster().Find(cid);
        if (ch == nullptr) continue;
        const party::BaseAttributes prev_base = ch->base;
        const auto sum = growth.GrantExp(host.Roster(), host.Catalog(), cid, MemberGrowthSlug(battle.roster, aid),
                                         share, &host.Runtime().Rules(), &host.Runtime().FrameArena());
        if (sum.unlocked_master_reward != party::MasterSpecialRewardKind::None) {
            if (party::MasterRoster::ClaimSpecialReward(sum.unlocked_master_reward, &host.Inventory(),
                                                        &host.MinigameState().unlocked_formations_mask)) {
                host.ShowToast("Master special reward unlocked!");
            }
        }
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

void ApplyBattleRoundRegen(SceneHost& host, BattleScene& battle) {
    const auto& scaling = host.ScalingState();
    const auto* rules = &host.Runtime().Rules();
    for (const BattlerId ally_id : battle.allies) {
        auto* actor = battle.roster.Find(ally_id);
        if (actor == nullptr || !actor->vitals.Alive()) continue;
        const std::array<std::pair<StrView, f64>, 2u> regen_params{
            {{"max_pool", static_cast<f64>(actor->stats.max_hp)}, {"regen_pct", 2.0}}};
        const auto regen_res = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.turn_regen"},
                                                            static_cast<f64>(actor->vitals.hp), "hp", regen_params);
        if (!regen_res.cancelled && regen_res.value > static_cast<f64>(actor->vitals.hp)) {
            actor->vitals.hp = std::min(actor->stats.max_hp, static_cast<i64>(std::llround(regen_res.value)));
        }
        const std::array<std::pair<StrView, f64>, 2u> ap_params{
            {{"max_pool", static_cast<f64>(actor->stats.max_ap)}, {"regen_pct", 2.0}}};
        const auto ap_res = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"battle.turn_regen"},
                                                         static_cast<f64>(actor->vitals.ap), "ap", ap_params);
        if (!ap_res.cancelled && ap_res.value > static_cast<f64>(actor->vitals.ap)) {
            actor->vitals.ap = std::min(actor->stats.max_ap, static_cast<i64>(std::llround(ap_res.value)));
        }
    }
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
    ApplyBattleRoundRegen(host, battle);

    battle.committed.clear();
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    // Ending handlers read the parts after the final hit and round recovery.
    StepBossProgram(host, battle);

    if (AllDead(battle.roster, battle.enemies) || battle.boss_ctx.retreat_triggered ||
        (battle.boss_ctx.battle_result & BossRules::kBattleResultVictory)) {
        if (const auto* bprog = host.Bosses().Find(battle.encounter_id);
            bprog != nullptr && bprog->on_ending != nullptr) {
            battle.ending_decision = bprog->on_ending(*bprog, battle.boss_ctx, BossRules::kBattleResultVictory,
                                                      static_cast<u8>(host.ScenarioState().script_vars[0]));
        }
        GrantBossSkills(host, battle);
        battle.phase = BattlePhase::Victory;
        const bool enc_boss = host.Bosses().Find(battle.encounter_id) != nullptr;
        const std::vector<Enemy> reward_defs = extras::BuildScaledRewardDefs(
            host.ScalingState(), battle.enemy_defs, extras::ComputePartyAverageLevel(battle.roster, battle.allies),
            enc_boss, host.EnhancedSettings().exp_mult_pct, host.EnhancedSettings().currency_mult_pct);
        battle.end_state =
            story::battle::BattleVictory::Begin(battle.roster, reward_defs, battle.allies, combat_opts, battle.resolver,
                                                host.BattleRng(), &host.Inventory(), &host.Bus(), &host.Roster());
        ApplyVictoryLevelUps(host, battle);
        ++host.MinigameState().battles_without_rest;
        {
            field::FairyVillageController village{};
            if (host.Catalog().HasCatalog()) village.HydrateFromCatalog(host.Catalog());
            village.SetVanillaCap(host.ScalingState().vanilla_caps);
            if (host.MinigameState().fairy_village.initialized) {
                village.ImportState(save::RestoreFairyVillageState(host.MinigameState().fairy_village));
            }
            village.AdvanceBattles(1u, &host.Inventory());
            host.MinigameState().fairy_village = save::CaptureFairyVillageState(village.ExportState());
        }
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

story::battle::BattleStepContext StepContext(SceneHost& host, BattleScene& battle,
                                             const battle::CombatOptions& combat_opts) {
    return {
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
    };
}

void BeginNextScheduledTurn(SceneHost& host, BattleScene& battle, const battle::CombatOptions& opts,
                            bool resume = false) {
    const auto* scheduled = battle.scheduler.NextTurn();
    if (!scheduled) return;
    const auto& next = *scheduled;
    if (!resume && next.extra_turn && next.is_ally && CanCommand(battle.roster, next.actor) && !battle.auto_battle) {
        battle.phase = BattlePhase::ExCommand;
        battle.active_actor_index =
            static_cast<usize>(std::ranges::find(battle.allies, next.actor) - battle.allies.begin());
        battle.committed.clear();
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
        battle.banner = std::format("{} - EX Turn!", MemberDisplayName(battle.roster, next.actor));
        return;
    }
    if (next.extra_turn && next.is_ally && battle.auto_battle) {
        battle.committed.clear();
        battle.committed.emplace_back(next.actor, CommandChoice{.kind = ActionKind::Attack,
                                                                .target = FirstLiving(battle.roster, battle.enemies)});
    }
    auto choice = story::battle::BattleRound::ChooseTurn(StepContext(host, battle, opts));
    battle.exec_actor = next.actor;
    if (choice.kind != ActionKind::None) DispatchBossEvent(host, battle, story::boss::BossEvent::ActionStart, &choice);
    battle.exec_kind = choice.kind;
    battle.exec_target = choice.target;
    const auto action_id = choice.action_id;
    UpdateTurnActionBanner(host, battle, next, action_id);
    battle.exec_turn_ticks = EffectiveTurnDuration(battle);
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_magic.impact_fired = false;
    battle.bmagic_ctx.impact_fired = false;
    if (choice.kind != ActionKind::None)
        TriggerTurnActionEffects(
            host, battle, TurnActionEffectDesc{battle.exec_actor, battle.exec_target, battle.exec_kind, action_id});
}

bool ResolveBattleImpactTick(SceneHost& host, BattleScene& battle, battle::CombatOptions& combat_opts,
                             const sdk::HostServiceTable* services) {
    host.Bus().FlushType<DamageDealt>();
    std::vector<DamageDealt> turn_damage{};
    const auto sub = host.Bus().Subscribe<DamageDealt>([&](const DamageDealt& ev) { turn_damage.push_back(ev); });
    const auto turn = story::battle::BattleRound::Step(StepContext(host, battle, combat_opts));
    host.Bus().FlushType<DamageDealt>();
    if (!turn_damage.empty()) {
        if (battle.boss_ctx.ryu_dragon_form && !battle.allies.empty() &&
            std::ranges::any_of(turn_damage, [&](const DamageDealt& ev) {
                return ev.defender == battle.allies.front() && !ev.missed && !ev.healed;
            })) {
            battle.boss_ctx.reprisal_pending = true;
            battle.boss_ctx.target_selector = 0u;
        }
        EmitDamageEventPopups(services, turn_damage, battle.allies, battle.enemies, battle);
        SyncRoundPrevHp(battle.roster, battle.enemies, battle.round_prev_enemy_hp);
        SyncRoundPrevHp(battle.roster, battle.allies, battle.round_prev_party_hp);
    } else {
        EmitHpDeltaPopups(battle.roster, battle.enemies, battle.round_prev_enemy_hp, false, battle);
        EmitHpDeltaPopups(battle.roster, battle.allies, battle.round_prev_party_hp, true, battle);
    }
    DispatchBossEvent(host, battle, story::boss::BossEvent::TurnEnd);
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
    if (turn.victory || turn.defeat || turn.round_finished || battle.boss_ctx.retreat_triggered ||
        (battle.boss_ctx.battle_result & BossRules::kBattleResultVictory)) {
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

void StepExecuteBattlePhase(SceneHost& host, BattleScene& battle, const sdk::HostServiceTable* services) {
    const auto fixes = host.EnhancedSettings().EffectiveFixes();
    const battle::TurnOrderOptions order_opts{
        .rng_mode = host.BattleRng().Mode(),
        .fix_agility_ex_turn_tie = fixes.fix_agility_ex_turn_tie,
        .fix_enemy_ex_turns = fixes.fix_enemy_ex_turns,
        .separate_ex_round = true,
    };
    battle::CombatOptions combat_opts{};
    combat_opts.vanilla_caps = host.ScalingState().vanilla_caps;
    combat_opts.fixes = &fixes;
    combat_opts.rng_mode = host.BattleRng().Mode();
    combat_opts.catalog = &host.Catalog();
    combat_opts.party_roster = &host.Roster();
    combat_opts.dragon_catalog = &host.Dragons();
    combat_opts.influence = &battle.roster.influence;
    combat_opts.preemptive = battle.scheduler.Preemptive();
    constexpr u32 kMidasStone = 7u;
    combat_opts.midas_stone = std::ranges::any_of(battle.allies, [&](BattlerId id) {
        const auto* actor = battle.roster.Find(id);
        return actor && (actor->equipment.Get(party::EquipSlot::Acc1) == kMidasStone ||
                         actor->equipment.Get(party::EquipSlot::Acc2) == kMidasStone);
    });
    combat_opts.scaling = &host.ScalingState();
    combat_opts.party_avg_level = extras::ComputePartyAverageLevel(battle.roster, battle.allies);
    combat_opts.rules = &host.Runtime().Rules();

    if (!battle.round_initialized) {
        SnapshotRoundHp(battle);
        DispatchBossEvent(host, battle, story::boss::BossEvent::RestartEnd);
        for (auto id : battle.allies) {
            auto* actor = battle.roster.Find(id);
            if (!actor || !actor->source_character) continue;
            const auto* member = host.Roster().Find(*actor->source_character);
            actor->flags.can_counter = member && member->progression.HasAnySkill(battle::kAbilityCounter);
        }
        ApplyEnemyActionTickets(host, battle);
        story::battle::BattleRound::Begin(battle.roster, battle.allies, battle.enemies, battle.committed, order_opts,
                                          battle.scheduler, host.BattleRng());
        battle.round_initialized = true;
        if (battle.boss_ctx.inserted_first_turn && battle.boss_ctx.inserted_turn_slot < battle.allies.size()) {
            battle.scheduler.Prioritize(battle.allies[battle.boss_ctx.inserted_turn_slot]);
            battle.boss_ctx.inserted_first_turn = false;
        }
        if (!battle.scheduler.NextTurn()) {
            (void)story::battle::BattleRound::Step(StepContext(host, battle, combat_opts));
            FinalizeBattleRound(host, battle, combat_opts);
            return;
        }
        BeginNextScheduledTurn(host, battle, combat_opts);
    } else if (!battle.exec_actor.Valid()) {
        BeginNextScheduledTurn(host, battle, combat_opts, true);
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
        if (ResolveBattleImpactTick(host, battle, combat_opts, services)) return;
    }
    if ((battle.exec_turn_ticks == 0u && !spell_active) || capped) {
        if (capped) {
            battle.active_bmagic_prog = nullptr;
            battle.bmagic_ctx.magic_id = 0u;
            battle.bmagic_ctx.finished = true;
            battle.active_magic.finished = true;
        }
        if (battle.scheduler.NextTurn()) {
            BeginNextScheduledTurn(host, battle, combat_opts);
        } else {
            FinalizeBattleRound(host, battle, combat_opts);
        }
    }
}

} // namespace bof3::scene::battle_detail
