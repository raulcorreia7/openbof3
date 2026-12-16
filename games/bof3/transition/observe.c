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
    for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        unsigned shift;
        for (shift = 0; shift < 32; shift += 8) hash = (hash ^ ((fields[i] >> shift) & 255u)) * UINT64_C(1099511628211);
    }
    return hash;
}
