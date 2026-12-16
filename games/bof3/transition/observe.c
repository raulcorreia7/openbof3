#include "overlays/scenario/scena00/00/scena00_00.h"
#include "overlays/title/game/01/game_01.h"
#include "slus/state_view.h"

#include <stdint.h>

unsigned transition_title_state(void) {
    return g_UITitleState;
}

unsigned transition_title_gate(void) {
    return g_UITitleInputGate;
}

static uint64_t hash_words(uint64_t hash, const uint32_t* fields, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        unsigned shift;
        for (shift = 0; shift < 32; shift += 8) hash = (hash ^ ((fields[i] >> shift) & 255u)) * UINT64_C(1099511628211);
    }
    return hash;
}

// Hash explicit little-endian words. Host pointers, padding and unloaded overlay
// data must not enter the replay. The scene flags are unbound before Scene_Start.
uint64_t transition_mine_digest(uint64_t hash, unsigned tick, unsigned seed) {
    Bof3StateView view;
    Bof3Hook_GetLiveStateView(&view);
    const GameAreaState* area = view.area_state;
    const ScenarioState* scene = view.scenario_state;
    const Actor* actors = view.field_actors;
    const AreaCamera* camera = view.camera_state;
    const SaveData* save = view.save_data;
    const Character* hero = &save->characters[0];
    unsigned live = 0;
    unsigned i;
    for (i = 0; i < view.actor_capacity; ++i) live += (actors[i].header.flags & ACTOR_FLAG_IN_USE) != 0;
    const uint32_t fields[] = {tick,
                               seed,
                               g_GameMode,
                               g_GameEntrySubstate,
                               area->area_id,
                               scene->scenario_id,
                               scene->mode,
                               scene->step,
                               scene->sub_step,
                               scene->timer,
                               live,
                               actors[0].pos.x.fixed,
                               actors[0].pos.y.fixed,
                               actors[0].pos.z.fixed,
                               camera->x,
                               camera->y,
                               camera->height,
                               hero->level,
                               hero->hp,
                               hero->ap,
                               hero->name[0],
                               g_ScriptVarsReq.byte,
                               g_ScriptVars[2],
                               g_ScriptVars[3],
                               g_AreaFocus.z.fixed,
                               g_AreaCameraOffsetZ,
                               g_AreaCameraRefreshCount,
                               actors[2].pos.x.fixed,
                               actors[2].pos.y.fixed,
                               g_GameFlags,
                               g_SceneFlags ? g_SceneFlags[0] : 0,
                               g_SceneFlags ? g_SceneFlags[1] : 0};
    return hash_words(hash, fields, sizeof(fields) / sizeof(fields[0]));
}

// The leader is a party record, separate from the scene actors. Field movement
// uses arg.count as Actor.timer, timer as Actor.counter and vars[0..2] as velocity.
uint64_t transition_leader_digest(uint64_t hash) {
    const PartyMember* leader = &g_Game.members[0];
    const uint32_t fields[] = {
        g_Game.input,
        g_Game.walk_flags,
        g_Game.action_cooldown,
        leader->header.flags,
        leader->header.mode,
        leader->header.step,
        leader->sub.sub_step,
        leader->facing,
        leader->u.field.counter.unsigned_value,
        leader->u.field.mode.unsigned_value,
        leader->u.field.step.unsigned_value,
        leader->status.field.flags.unsigned_value,
        leader->arg.count,
        leader->timer,
        leader->param.vars,
        leader->fade.vars,
        leader->vars[0],
        leader->vars[1],
        leader->vars[2],
        leader->pos.x.fixed,
        leader->pos.y.fixed,
        leader->pos.z.fixed,
        leader->script_record,
        leader->script_pc,
        leader->anim_delay,
        leader->script_step_count,
        leader->frame_cells,
        g_AreaCamera.scroll_x.fixed,
        g_AreaCamera.scroll_y.fixed,
        g_AreaCameraSpeed,
        g_AreaCameraHeightDelta,
    };
    return hash_words(hash, fields, sizeof(fields) / sizeof(fields[0]));
}

// Field camera traces include the dispatch phase and the remembered release direction.
uint64_t transition_look_digest(uint64_t hash, unsigned tick) {
    const uint32_t fields[] = {tick,
                               g_GameMode,
                               g_GameEntrySubstate,
                               g_GameRequest,
                               g_AreaCameraAngle.vx,
                               g_AreaCameraAngle.vz,
                               g_SysThreads[0].tail.game_entry.pad_29[0]};
    return hash_words(hash, fields, sizeof(fields) / sizeof(fields[0]));
}

// Both mine encounters run through their commands. Before Battle_Reset the
// party's turn storage still aliases field movement counters and a script pointer.
uint64_t transition_battle_digest(uint64_t hash, unsigned tick, unsigned seed) {
    if (g_GameMode != GAME_MODE_BATTLE) return hash;
    const BattleState* b = &g_Battle;
    const uint32_t phase[] = {tick,          seed,          g_GameEntrySubstate, b->encounter,
                              b->phase.mode, b->phase.step, b->phase.sub_step};
    hash = hash_words(hash, phase, sizeof(phase) / sizeof(phase[0]));
    if (b->phase.mode == BATTLE_MODE_ENTRANCE && b->phase.step == 0) return hash;
    const uint32_t turn[] = {b->flags,
                             b->boss_flags,
                             b->step_counter,
                             b->work,
                             b->ui_mode,
                             b->ui_step,
                             b->selection_latch,
                             b->command_count,
                             b->turn_count,
                             b->turn_cursor,
                             b->active_battler,
                             b->action_type,
                             b->action_id,
                             b->target_selector,
                             b->target,
                             b->pending_slot_flags,
                             b->enemy_count,
                             b->living_enemy_count,
                             b->outcome.event_flags,
                             b->outcome.result};
    hash = hash_words(hash, turn, sizeof(turn) / sizeof(turn[0]));
    for (unsigned i = 0; i < b->turn_count && i < BATTLE_TURN_SLOT_COUNT; ++i) {
        const uint32_t slot = b->turn_order[i];
        hash = hash_words(hash, &slot, 1);
    }
    const PartyMember* p = &g_Game.members[0];
    const uint32_t hero[] = {p->chr.hp,
                             p->u.turn.command.type,
                             p->u.turn.command.id,
                             p->u.turn.command.target,
                             p->u.turn.damage_flags.value,
                             p->u.turn.action_flags.value,
                             p->u.turn.target_flags,
                             p->u.turn.target_flags ? p->u.turn.hp_change : 0};
    hash = hash_words(hash, hero, sizeof(hero) / sizeof(hero[0]));
    for (unsigned i = 0; i < b->enemy_count && i < BATTLE_ENEMY_SLOT_COUNT; ++i) {
        const EnemyBattler* e = &g_BattleEnemyBattlers[i];
        const uint32_t enemy[] = {e->enemy_id.value,
                                  e->choice_ai,
                                  e->header.mode,
                                  e->header.step,
                                  e->script_record,
                                  e->frame_cells,
                                  e->hp,
                                  e->stats.max_hp,
                                  e->status,
                                  e->turn.command.type,
                                  e->turn.hp_change,
                                  e->turn.damage_flags.value};
        hash = hash_words(hash, enemy, sizeof(enemy) / sizeof(enemy[0]));
    }
    return hash;
}
