#include <bof3/systems/party/post_battle_recovery.hpp>
#include <bof3/systems/party/roster.hpp>

#include "battle_internal.hpp"

#include <format>

namespace bof3::scene {
using namespace ::core::literals;
using namespace battle_detail;

namespace {

constexpr u32 kBattleOnlyStatusMask =
    static_cast<u32>(kBattleStatusSleeping | kBattleStatusConfused | kBattleStatusBlind | kBattleStatusParalyzed);

void RevertAllActiveDragons(SceneHost& host, BattleScene& battle) {
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        if (actor->active_dragon.active) {
            (void)battle::CombatResolver::ResolveDragon(
                battle.roster, host.Content(), aid,
                {.kind = ActionKind::Dragon, .action_id = battle::kAbilityRestoreForm}, battle.allies, battle.enemies,
                battle.formation, {}, host.BattleRng());
        }
        actor->dragon_form.weretiger = false;
        if (actor->source_character) (void)party::DragonCatalog::Revert(host.Roster(), *actor->source_character);
    }
}

void CleanupBattleState(SceneHost& host, BattleScene& battle, party::BattleOutcome outcome) {
    RevertAllActiveDragons(host, battle);
    for (const BattlerId aid : battle.allies) {
        auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        battle::DetachModifiersBySource(*actor, "bof3.battle_buff"_id);
        battle::DetachModifiersBySource(*actor, "bof3.battle_debuff"_id);
        battle::DetachModifiersBySource(*actor, "bof3.formation"_id);
        actor->ailments.mask &= ~kBattleOnlyStatusMask;
        actor->combatant.guarding = false;
        actor->combatant.observing = false;
    }
    (void)battle.roster.ResolveAllDirtyStats();
    battle.roster.SyncBackToParty(host.Roster());
    (void)host.Roster().ResolveAllDirtyStats();
    if (outcome != party::BattleOutcome::Defeat) {
        (void)party::ApplyPostBattleRecovery(host.Roster(), party::RecoveryMode::Revive, outcome);
    }
    battle.roster.Clear();
    battle.allies.clear();
    battle.enemies.clear();
    battle.living_enemy_pool.clear();
    battle.dragon_ap_turns.clear();
}

void PrepareOpening(SceneHost& host, BattleScene& battle) {
    constexpr u32 kMaxChance = 100u;
    const bof3::PartyRoster::Initiative initiative{};
    const auto chance = [&](usize slot) {
        auto* actor = battle.roster.Find(battle.allies[slot]);
        const auto* member = actor && actor->source_character ? host.Roster().Find(*actor->source_character) : nullptr;
        if (!member) return initiative.vacant_chance;
        const auto bonus = host.Masters().ComputeSecondaryModifiers(*member);
        return static_cast<u32>(std::clamp<i64>(i64{initiative.vacant_chance} + bonus.surprise_chance, 0, kMaxChance));
    };
    if (battle.scripted || host.Bosses().Find(battle.encounter_id) || battle.scheduler.Preemptive() ||
        battle.scheduler.AmbushPending())
        return;
    const auto outcome = initiative.Roll(
        battle.allies.size(), [&] { return host.BattleRng().RangeU32(0u, kMaxChance); }, chance, [](usize) {});
    battle.scheduler.Reset(outcome == bof3::PartyRoster::Surprise::Party,
                           outcome == bof3::PartyRoster::Surprise::Enemy);
    if (battle.scheduler.Preemptive()) battle.banner = "Preemptive strike!";
    if (battle.scheduler.AmbushPending()) battle.banner = "Ambush!";
}

void BeginExecutePhase(SceneHost& host, BattleScene& battle) {
    battle.phase = BattlePhase::Execute;
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    battle.exec_turn_ticks = 0u;
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, 0u);
    DispatchBossEvent(host, battle, story::boss::BossEvent::RestartBegin);
}

void AdvanceCommandMemberOrExecute(SceneHost& host, BattleScene& battle) {
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, battle.active_actor_index + 1u);
    if (battle.active_actor_index >= battle.allies.size()) {
        BeginExecutePhase(host, battle);
    } else {
        battle.ring.Reset();
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
}

} // namespace

void battle_detail::QueueCommand(SceneHost& host, BattleScene& battle, CommandChoice choice) {
    if (battle.active_actor_index >= battle.allies.size()) return;
    const BattlerId actor = battle.allies[battle.active_actor_index];

    const auto* acting_member = battle.roster.Find(actor);
    if (acting_member && acting_member->active_dragon.active && choice.kind == ActionKind::Ability)
        choice.kind = ActionKind::Dragon;
    if (!choice.target.Valid()) {
        choice.target = battle.targeting_allies ? actor : FirstLiving(battle.roster, battle.enemies);
    }
    if (choice.kind == ActionKind::Examine || choice.kind == ActionKind::Observe) {
        if (choice.kind == ActionKind::Examine) {
            PerformExamineAction(host, battle, choice.target);
        } else {
            battle.banner = "Observing enemy...";
        }
        if (auto* acting = battle.roster.Find(actor)) {
            acting->flags.examining = true;
            acting->flags.examine_target = choice.target;
            acting->combatant.observing = true;
        }
    }
    if (battle.phase == BattlePhase::ExCommand) {
        battle.committed.clear();
        battle.committed.emplace_back(actor, choice);
        battle.phase = BattlePhase::Execute;
        battle.exec_actor = kInvalidBattlerId;
        return;
    }
    battle.committed.emplace_back(actor, choice);
    AdvanceCommandMemberOrExecute(host, battle);
}

namespace {
void ApplyBattleEndingScenarioVars(SceneHost& host, const BattleScene& battle) noexcept {
    if (battle.ending_decision.set_sub_step) host.ScenarioState().sub_step = battle.ending_decision.sub_step;
    if (battle.ending_decision.set_script_var0)
        host.ScenarioState().script_vars[0] = battle.ending_decision.script_var0;
}

void StepVictoryBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    AdvanceEnemyDeathTimers(battle);
    if (!ack) return;
    host.PlaySfxCue(sfx::kConfirm);
    bool more = story::battle::BattleVictory::Advance(battle.end_state, true);
    if (more && battle.end_state.step == story::battle::VictoryStep::LevelUp && battle.level_ups.empty()) {
        more = story::battle::BattleVictory::Advance(battle.end_state, true);
    }
    if (!more) {
        ApplyBattleEndingScenarioVars(host, battle);
        CleanupBattleState(host, battle, party::BattleOutcome::Victory);
        host.ReturnToField();
    }
}

void StepEscapedBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    if (ack || battle.action_ticks == 0u) {
        CleanupBattleState(host, battle, party::BattleOutcome::ReturnToArea);
        host.ReturnToField();
    } else {
        --battle.action_ticks;
    }
}

void StepDefeatBattlePhase(SceneHost& host, BattleScene& battle, bool ack) {
    if (!ack) return;
    const bool to_area = battle.ending_decision.exit == BossEndingExit::ToArea ||
                         (host.SavedReturnLocation().valid && IsDevRoomArea(host.SavedReturnLocation().area_id));
    ApplyBattleEndingScenarioVars(host, battle);
    CleanupBattleState(host, battle, party::BattleOutcome::Defeat);
    if (to_area) {
        for (const CharacterId cid : host.Roster().active_members) {
            if (auto* ch = host.Roster().Find(cid); ch != nullptr && ch->vitals.hp <= 0) ch->vitals.hp = 1;
        }
        host.ReturnToField();
    } else {
        (void)host.ReplaceScene(kSceneIdGameOver);
    }
}

bool StepNonCommandBattlePhase(SceneHost& host, BattleScene& battle, u32 pressed,
                               const sdk::HostServiceTable* services) {
    const bool ack = (pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u;
    switch (battle.phase) {
    case BattlePhase::Victory:
        StepVictoryBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Escaped:
        StepEscapedBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Defeat:
        StepDefeatBattlePhase(host, battle, ack);
        return true;
    case BattlePhase::Execute:
        StepExecuteBattlePhase(host, battle, services);
        if (battle.phase == BattlePhase::Execute) StepBossProgram(host, battle);
        AdvanceEnemyDeathTimers(battle);
        return true;
    case BattlePhase::ExCommand:
    case BattlePhase::Command:
        return false;
    }
    return false;
}

void AutoCommitRemainingParty(SceneHost& host, BattleScene& battle) {
    const BattlerId target = FirstLiving(battle.roster, battle.enemies);
    if (battle.phase == BattlePhase::ExCommand) {
        QueueCommand(host, battle, {.kind = ActionKind::Attack, .target = target});
        return;
    }
    while (battle.active_actor_index < battle.allies.size()) {
        const BattlerId aid = battle.allies[battle.active_actor_index];
        if (CanCommand(battle.roster, aid)) {
            battle.committed.emplace_back(aid, CommandChoice{.kind = ActionKind::Attack, .target = target});
        }
        ++battle.active_actor_index;
    }
    BeginExecutePhase(host, battle);
}

void HandleCancelledMember(SceneHost& host, BattleScene& battle) {
    if (battle.committed.empty()) return;
    const BattlerId prev_actor = battle.committed.back().first;
    battle.committed.pop_back();
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == prev_actor) {
            battle.active_actor_index = i;
            break;
        }
    }
    battle.ring.Reset();
    battle.targeting_allies = false;
    RefreshEnemyTargetPool(battle);
    host.PlaySfxCue(sfx::kCancel);
}

} // namespace

Str MemberDisplayName(const CharacterIdentity& id) {
    return id.name[0] != '\0' ? Str{id.name.data()} : Str{"Ryu"};
}

Str MemberDisplayName(const party::PartyRoster& roster, CharacterId member) {
    const auto* ch = roster.Find(member);
    return ch != nullptr ? MemberDisplayName(ch->identity) : Str{"Ryu"};
}

Str MemberDisplayName(const battle::BattleRoster& roster, BattlerId member) {
    const auto* actor = roster.Find(member);
    return actor != nullptr ? MemberDisplayName(actor->identity) : Str{"Ryu"};
}

void RefreshEnemyTargetPool(BattleScene& battle) {
    battle.living_enemy_pool.clear();
    for (const BattlerId eid : battle.enemies) {
        if (IsAlive(battle.roster, eid)) battle.living_enemy_pool.push_back(eid);
    }
    battle.ring.SetTargetPool(battle.living_enemy_pool);
}

void SceneHost::StepBattleTick(BattleScene& battle, u32 pressed, u32 repeated, f64 fixed_dt) {
    battle.anim_tick += 1u;
    if (battle.hurt_flash_ticks > 0u) --battle.hurt_flash_ticks;
    if (battle.examine_ticks > 0u) --battle.examine_ticks;
    TickPopups(battle.popups);
    battle.vfx_emitter.BeginFrame();
    if (battle.anim_tick == 1u) PrepareOpening(*this, battle);
    if (IsBattleCommandPhase(battle.phase) || battle.phase == BattlePhase::Execute) {
        if (battle.anim_tick == 1u) DispatchBossEvent(*this, battle, story::boss::BossEvent::EffectsLoaded);
        DispatchBossEvent(*this, battle, story::boss::BossEvent::Tick);
        if (IsBattleCommandPhase(battle.phase)) StepBossProgram(*this, battle);
        if (battle.boss_ctx.last_sound_id != story::boss::kNoSoundId) {
            PlaySfxCue(static_cast<u8>(battle.boss_ctx.last_sound_id));
            battle.boss_ctx.last_sound_id = story::boss::kNoSoundId;
        }
    }
    StepActiveBattleVfx(*this, battle);

    if (StepNonCommandBattlePhase(*this, battle, pressed, m_services)) return;
    if (battle.phase == BattlePhase::Command) {
        battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, battle.active_actor_index);
        if (battle.active_actor_index == battle.allies.size() || battle.scheduler.AmbushPending()) {
            BeginExecutePhase(*this, battle);
            return;
        }
    }

    if (battle.auto_battle) {
        if ((pressed & sdk::kInputCancel) != 0u) {
            battle.auto_battle = false;
            battle.banner = "Auto-Battle Off";
            PlaySfxCue(sfx::kCancel);
            return;
        }
        AutoCommitRemainingParty(*this, battle);
        return;
    }

    battle.ring.Step(static_cast<f32>(fixed_dt));
    if (battle.submenu_open) {
        StepBattleSubmenu(*this, battle, repeated, pressed);
        return;
    }

    const battle::RingInput r_in{
        .up = (repeated & sdk::kInputUp) != 0u,
        .down = (repeated & sdk::kInputDown) != 0u,
        .left = (repeated & sdk::kInputLeft) != 0u,
        .right = (repeated & sdk::kInputRight) != 0u,
        .shoulder_left = (pressed & sdk::kInputPrevious) != 0u,
        .shoulder_right = (pressed & sdk::kInputNext) != 0u,
        .confirm = (pressed & sdk::kInputConfirm) != 0u,
        .cancel = (pressed & sdk::kInputCancel) != 0u,
        .toggle_all = (pressed & sdk::kInputAction) != 0u,
        .toggle_observe = (pressed & sdk::kInputAuxNorth) != 0u,
    };
    const auto res = battle.ring.HandleInput(r_in);
    if (r_in.cancel && battle.ring.Layer() == battle::RingLayer::Primary) {
        battle.targeting_allies = false;
        RefreshEnemyTargetPool(battle);
    }
    if (res.cancelled_member) {
        HandleCancelledMember(*this, battle);
    } else if (res.open_ability_menu) {
        PopulateSubmenu(*this, battle, false);
        if (!battle.submenu_open) battle.ring.Reset();
        PlaySfxCue(battle.submenu_open ? sfx::kConfirm : sfx::kError);
    } else if (res.open_item_menu) {
        PopulateSubmenu(*this, battle, true);
        if (!battle.submenu_open) battle.ring.Reset();
        PlaySfxCue(battle.submenu_open ? sfx::kConfirm : sfx::kError);
    } else if (res.open_formation_menu) {
        PopulateFormationSubmenu(*this, battle);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.open_equip_menu) {
        PopulateEquipSubmenu(*this, battle);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.toggle_auto_battle) {
        battle.auto_battle = !battle.auto_battle;
        battle.banner = battle.auto_battle ? "Auto-Battle On" : "Auto-Battle Off";
        PlaySfxCue(sfx::kConfirm);
        if (battle.auto_battle) AutoCommitRemainingParty(*this, battle);
    } else if (res.committed) {
        PlaySfxCue(sfx::kConfirm);
        QueueCommand(*this, battle, res.choice);
    } else if ((repeated & (sdk::kInputLeft | sdk::kInputRight | sdk::kInputUp | sdk::kInputDown)) != 0u ||
               (pressed & (sdk::kInputPrevious | sdk::kInputNext | sdk::kInputAuxNorth)) != 0u) {
        PlaySfxCue((pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u ? sfx::kRingSwitch : sfx::kCursor);
    }
}

} // namespace bof3::scene
