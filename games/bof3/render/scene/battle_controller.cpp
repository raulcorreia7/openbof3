#include <bof3/systems/party/post_battle_recovery.hpp>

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
        if (actor->source_character.has_value()) {
            if (auto* ch = host.Roster().Find(*actor->source_character)) {
                (void)party::DragonCatalog::Revert(*ch);
                actor->active_dragon = ch->active_dragon;
                actor->base = ch->base;
                actor->dirty_stats = true;
            }
        } else if (actor->active_dragon.active) {
            actor->active_dragon.saved_base.ApplyTo(actor->base);
            actor->active_dragon.active = false;
            actor->active_dragon.berserk = false;
            actor->active_dragon.controlled = true;
            actor->active_dragon.ap_per_turn = 0u;
            actor->dirty_stats = true;
        }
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

void BeginExecutePhase(SceneHost& host, BattleScene& battle) {
    battle.phase = BattlePhase::Execute;
    battle.round_initialized = false;
    battle.exec_actor = kInvalidBattlerId;
    battle.exec_target = kInvalidBattlerId;
    battle.exec_turn_ticks = 0u;
    battle.execute_elapsed_ticks = 0u;
    battle.execute_effects_triggered = false;
    battle.active_actor_index = NextLivingPartyIndex(battle.roster, battle.allies, 0u);
    if (const auto* boss = host.Bosses().Find(battle.encounter_id); boss && boss->on_event) {
        boss->on_event(*boss, battle.boss_ctx, story::boss::BossEvent::RestartBegin, 0u, 0u);
    }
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

void CommitPlayerCommand(SceneHost& host, BattleScene& battle, const battle::RingResult& res) {
    if (battle.active_actor_index >= battle.allies.size()) return;
    const BattlerId actor = battle.allies[battle.active_actor_index];

    CommandChoice choice = res.choice;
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
    battle.committed.emplace_back(actor, choice);
    AdvanceCommandMemberOrExecute(host, battle);
}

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
        host.EnterTitle(nullptr);
    }
}

bool StepNonCommandBattlePhase(SceneHost& host, BattleScene& battle, u32 pressed) {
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
        StepExecuteBattlePhase(host, battle);
        if (battle.phase == BattlePhase::Execute) StepBossProgram(host, battle);
        AdvanceEnemyDeathTimers(battle);
        return true;
    case BattlePhase::Command:
        return false;
    }
    return false;
}

void AutoCommitRemainingParty(SceneHost& host, BattleScene& battle) {
    const BattlerId target = FirstLiving(battle.roster, battle.enemies);
    while (battle.active_actor_index < battle.allies.size()) {
        const BattlerId aid = battle.allies[battle.active_actor_index];
        if (IsAlive(battle.roster, aid)) {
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

bool TryAutoCommitBerserkMember(SceneHost& host, BattleScene& battle) {
    if (battle.active_actor_index >= battle.allies.size()) return false;
    const BattlerId actor_id = battle.allies[battle.active_actor_index];
    const auto* actor = battle.roster.Find(actor_id);
    if (actor == nullptr || !actor->active_dragon.active || !actor->active_dragon.berserk) return false;
    const BattlerId target = FirstLiving(battle.roster, battle.enemies);
    const auto& sdef = host.Dragons().Splice(actor->active_dragon.form);
    CommandChoice ch{.kind = ActionKind::Attack, .target = target};
    if (sdef.ability_count > 0u && sdef.abilities[0] != 0u) {
        ch.kind = ActionKind::Dragon;
        ch.action_id = sdef.abilities[0];
    }
    battle.committed.emplace_back(actor_id, ch);
    battle.banner = std::format("{} acts berserk!", MemberDisplayName(actor->identity));
    AdvanceCommandMemberOrExecute(host, battle);
    return true;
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
    if (battle.phase == BattlePhase::Command || battle.phase == BattlePhase::Execute) {
        if (const auto* boss = Bosses().Find(battle.encounter_id); boss && boss->on_event) {
            auto& ctx = battle.boss_ctx;
            ctx.prim_emitter = &battle.vfx_emitter;
            if (battle.anim_tick == 1u) boss->on_event(*boss, ctx, story::boss::BossEvent::EffectsLoaded, 0u, 0u);
            boss->on_event(*boss, ctx, story::boss::BossEvent::Tick, ctx.active_battler, 0u);
        }
        if (battle.phase == BattlePhase::Command) StepBossProgram(*this, battle);
        if (battle.boss_ctx.last_sound_id != story::boss::kNoSoundId) {
            PlaySfxCue(static_cast<u8>(battle.boss_ctx.last_sound_id));
            battle.boss_ctx.last_sound_id = story::boss::kNoSoundId;
        }
    }
    StepActiveBattleVfx(*this, battle);

    if (StepNonCommandBattlePhase(*this, battle, pressed)) return;
    if (TryAutoCommitBerserkMember(*this, battle)) return;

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
    if (res.cancelled_member) {
        HandleCancelledMember(*this, battle);
    } else if (res.open_ability_menu) {
        PopulateSubmenu(*this, battle, false);
        PlaySfxCue(sfx::kConfirm);
    } else if (res.open_item_menu) {
        PopulateSubmenu(*this, battle, true);
        PlaySfxCue(sfx::kConfirm);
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
        CommitPlayerCommand(*this, battle, res);
    } else if ((repeated & (sdk::kInputLeft | sdk::kInputRight | sdk::kInputUp | sdk::kInputDown)) != 0u ||
               (pressed & (sdk::kInputPrevious | sdk::kInputNext | sdk::kInputAuxNorth)) != 0u) {
        PlaySfxCue((pressed & (sdk::kInputPrevious | sdk::kInputNext)) != 0u ? sfx::kRingSwitch : sfx::kCursor);
    }
}

} // namespace bof3::scene
