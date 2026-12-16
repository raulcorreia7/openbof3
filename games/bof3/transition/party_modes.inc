#include "session_party_modes.h"

void party_frame_gather(void) { Game_GatherUpdate(); }
unsigned party_frame_size(void) { return g_PartySize < 2 ? 1u : (g_PartySize == 3 ? 3u : 2u); }
int party_frame_locked(unsigned slot) { return ((g_GameFlags | g_AreaWalkFlags) & BIT(slot)) != 0; }
void party_frame_leader(void) {
    g_GameState = g_Game.members;
    SELF_SET(g_Game.members);
    Party_UpdateLeader();
}
void party_frame_follower(unsigned slot) {
    g_GameState = &g_Game.members[slot];
    SELF_SET((u8*)&g_Game.members[slot]);
    Party_UpdateFollower();
}

MATCH void Party_RunFrame(void) { session_party_frame(); }

unsigned switch_party_size(void) { return g_PartySize; }
unsigned switch_leader_facing(void) { return g_Game.members[0].facing; }
int switch_leader_x(void) { return g_Game.members[0].pos.x.fixed; }
int switch_leader_y(void) { return g_Game.members[0].pos.y.fixed; }
int switch_leader_height(void) { return COORD_INT(g_Game.members[0].pos.z); }
int switch_leader_on_map(void) { return (g_Game.members[0].status.field.flags.unsigned_value & 1u) != 0; }
unsigned switch_saved_flags(void) { return g_GameState->status.field.flags.unsigned_value; }
void switch_select_member(unsigned slot) { SELF_SET(&g_Game.members[slot]); }
void switch_select_leader(int reset_state) {
    if (reset_state) g_GameState = g_Game.members;
    SELF_SET(g_Game.members);
}
unsigned switch_member_mode(unsigned slot) { return g_Game.members[slot].header.mode; }
unsigned switch_member_width(unsigned slot) { return g_Game.members[slot].speed; }
unsigned switch_member_facing(unsigned slot) { return g_Game.members[slot].facing; }
int switch_member_tint(unsigned slot) { return (s8)g_Game.members[slot].tint.rgb.r; }
int switch_read_height(int x, int y) { return Area_HeightRead(x, y); }
int switch_probe_spot(int x, int y, unsigned width, int height) {
    return (Game_TestPlacement(x, y, width & BYTE_MASK, (s16)height) & BYTE_MASK) != 0;
}
void switch_stage_xy(int x, int y) {
    SP_REF(s32, 0x8) = x;
    SP_REF(s32, 0xC) = y;
}
void switch_stage_height(int height) { SP_REF(s16, 0x2) = (s16)height; }
int switch_staged_x(void) { return SP_REF(s32, 0x8); }
int switch_staged_y(void) { return SP_REF(s32, 0xC); }
unsigned switch_save_and_clear_timer(void) {
    Actor* work = SELF(Actor);
    const u8 saved = work->timer;
    work->timer = 0u;
    return saved;
}
void switch_restore_timer(unsigned saved) { SELF(Actor)->timer = (u8)saved; }
void switch_mark_switching(unsigned slot) {
    Party_BattlersClearState(slot & BYTE_MASK);
    SELF(PartyMember)->header.mode = 3;
    Actor_SetSemiTransparent();
    SELF(PartyMember)->tint.rgb.flags = 1;
}
void switch_advance_step(void) { ++g_Game.members[0].header.step; }
void switch_set_step(unsigned step) { g_Game.members[0].header.step = (u8)step; }
unsigned switch_spin_leader(int delta) {
    Actor* actor = SELF(Actor);
    actor->timer = (u8)(actor->timer + delta);
    actor->direction = (actor->direction + 1u) & 0x7u;
    Script_Select(actor->direction);
    return SELF(Actor)->timer;
}
unsigned switch_leader_timer(void) { return g_Game.members[0].arg.count; }
void switch_set_member_tint(unsigned slot, int level) {
    PartyMember* work = &g_Game.members[slot];
    work->tint.rgb.r = (u8)level;
    work->tint.rgb.g = work->tint.rgb.r;
    work->tint.rgb.b = work->tint.rgb.r;
}
void switch_finish_member(unsigned slot) {
    (void)slot;
    GFX_PaletteLoad(GAME_PALETTE_STAGE + (SELF(Actor)->vars[2] << 6), 0);
    SELF(Actor)->header.flags &= ~ACTOR_FLAG_SEMI_TRANSPARENT;
    ACTOR_CLEAR_TINT();
    SELF(Actor)->tint.rgb.flags = 0;
    SELF(Actor)->timer = 0;
    Actor_ClearVelocity();
    SELF(Actor)->args[0] = 0;
    SELF(Actor)->args[1] = 0;
    SELF(Actor)->gravity = 0;
}
void switch_swap_members(unsigned first, unsigned second) { Party_BattlersSwapRows(first, second, 1); }
void switch_load_member(unsigned slot, unsigned saved_flags) {
    PartyMember* member = &g_Game.members[slot];
    SELF_SET(member);
    g_GameState = member;
    Party_MemberLoadSprite(member->chr.character_id, slot & BYTE_MASK);
    g_GameState->status.field.flags.unsigned_value = (u8)saved_flags;
    if (g_GameState->status.field.flags.unsigned_value & 1u) SELF(PartyMember)->draw_layer = 4;
    g_GameState->chr = g_SaveData.characters[g_CharSlot[g_GameState->chr.character_id]];
    g_GameState->character_index = g_CharSlot[g_GameState->chr.character_id];
    g_PartyFieldOrder[slot] = g_GameState->chr.character_id;
}
void switch_set_follower_facing(unsigned slot, unsigned facing) {
    (void)slot;
    Actor_SetSemiTransparent();
    SELF(PartyMember)->header.flags &= 0xBFu;
    SELF(PartyMember)->tint.rgb.flags = 1;
    SELF(PartyMember)->facing = (u8)facing;
}
void switch_set_member_xy(unsigned slot, int x, int y) {
    (void)slot;
    SELF(PartyMember)->pos.x.fixed = x;
    SELF(PartyMember)->pos.y.fixed = y;
}
void switch_set_member_height(unsigned slot, int height) {
    (void)slot;
    COORD_INT(SELF(PartyMember)->pos.z) = (s16)height;
}
void switch_select_script(unsigned facing) { Script_Select((u8)facing); }
struct SwitchCamera switch_camera(void) {
    return (struct SwitchCamera){g_AreaScrollTargetCoordX.fixed, g_AreaScrollTargetCoordY.fixed, g_AreaCameraHeight};
}
void switch_apply_camera(unsigned speed, int target_x, int target_y, int height_delta) {
    g_AreaCameraSpeed = (s16)speed;
    g_AreaScrollTargetCoordX.fixed = target_x;
    g_AreaScrollTargetCoordY.fixed = target_y;
    g_AreaCameraHeightDelta = (s16)height_delta;
}
void switch_set_leader_timer(unsigned ticks) { SELF(PartyMember)->arg.count = (u8)ticks; }
int switch_camera_moving(void) { return g_AreaCameraMoving != 0; }
void switch_finish(void) {
    g_AreaWalkFlags &= ~AREA_WALK_LEADER_SWITCH_ACTIVE;
    Area_ScrollAdvance(COORD_INT(SELF(Actor)->pos.z));
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
}

MATCH void Game_LeaderSwitchUpdate(void) { session_leader_switch(SELF(Actor)->header.step); }

void menu_request(void) {
    SELF(Actor)->header.step = GAME_MENU_RUN_STEP_WAIT_CLOSE;
    g_GameRequest = GAME_REQUEST_MENU;
}
int menu_open(void) { return g_GameRequest == GAME_REQUEST_MENU; }
void menu_close(void) {
    g_AreaWalkFlags &= ~AREA_WALK_MENU_ACTIVE;
    SELF(Actor)->header.mode = 1;
    ACTOR_CLEAR_STEP();
}

MATCH void Game_MenuRun(void) { session_menu_run(SELF(Actor)->header.step); }

int battle_gather_is_random(void) { return BATTLE_IS_RANDOM() != 0; }
void battle_gather_roll_preemptive(void) { Party_RollPreemptiveBattle(); }
unsigned battle_gather_party_size(int waiting) {
    if (!waiting) return g_Game.party_size;
    return g_Game.party_size < 2 ? 1u : (g_Game.party_size == 3 ? 3u : 2u);
}
void battle_gather_prepare_follower(unsigned slot) {
    Party_BattlersClearState(slot & BYTE_MASK);
    g_Game.members[slot].header.mode = 5;
}
void battle_gather_clear_indicator(void) { SELF(Actor)->param.value = GAME_NONE; }
void battle_gather_set_wait_step(void) { SELF(Actor)->header.step = GAME_BATTLE_GATHER_STEP_WAIT; }
int battle_gather_indicator_pending(void) { return SELF(Actor)->param.value != GAME_NONE; }
int battle_gather_indicator_done(void) { return g_SpawnedActors[SELF(Actor)->param.value].header.flags == 0; }
int battle_gather_follower_ready(unsigned slot) { return g_Game.members[slot].header.mode == 5; }
void battle_gather_start_battle(void) {
    SELF(Actor)->param.value = 0;
    g_GameRequest = GAME_REQUEST_BATTLE;
    g_AreaWalkFlags &= ~AREA_WALK_TRANSITION;
}

MATCH void Game_BattleGatherUpdate(void) { session_battle_gather(SELF(Actor)->header.step); }

void personal_clear_mode(void) { g_Game.current->u.field.mode.unsigned_value = 0u; }
void personal_run_handler(void) {
    g_PersonalActionHandlers[g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK]();
}
int personal_mode_cleared(void) { return g_Game.current->u.field.mode.unsigned_value == 0u; }
void personal_finish(int follower) {
    Script_Request(SELF(Actor)->direction);
    SELF(Actor)->timer = 0;
    Party_BattlersClearState(follower ? SELF(Actor)->vars[2] : CHAR_INDEX_RYU);
    SELF(Actor)->header.mode = 1;
    SELF(Actor)->param.value = 0;
    if (follower) Party_FollowerWalk();
    else Party_LeaderIdle();
}

MATCH void Game_PersonalActionUpdate(void) {
    const struct PersonalContext context = {
        0, g_Game.input != 0, 0, 0, 0, 0, 0, 0, 0, 0,
    };
    session_personal_action(&context);
}

MATCH void Area_WaitLeaderSwitch(void) {
    if (session_follower_resume((g_Game.walk_flags & AREA_WALK_LEADER_SWITCH_ACTIVE) != 0))
        SELF(Actor)->header.mode = 1;
}

MATCH void Area_WaitMenu(void) {
    if (session_follower_resume((g_Game.walk_flags & AREA_WALK_MENU_ACTIVE) != 0)) SELF(Actor)->header.mode = 1;
}

MATCH void Area_FollowerDoNothing(void) {}

MATCH void Area_FollowerPersonalAction(void) {
    const Actor* actor = SELF(Actor);
    const Actor* target = (const Actor*)&g_Game.members[actor->vars[3]];
    const u8 count = target->timer;
    const int tx = (s32)((u32)target->pos.x.fixed + (u32)target->vel.x * count);
    const int ty = (s32)((u32)target->pos.y.fixed + (u32)target->vel.y * count);
    const int leader_busy = ((g_Game.members[0].chr.character_id == CHAR_ID_TEEPO) ||
                             (g_Game.members[0].chr.character_id == CHAR_ID_PECO)) &&
                            g_Game.members[0].header.mode == 0x0A && g_Game.members[0].header.step == 0x01;
    const struct PersonalContext context = {
        1,
        0,
        leader_busy,
        g_GameRequest != GAME_REQUEST_IDLE,
        (g_Game.walk_flags & (AREA_WALK_LEADER_SWITCH_ACTIVE | AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION)) != 0,
        actor->pos.x.fixed,
        actor->pos.y.fixed,
        tx,
        ty,
        target->voice_flags.scene_flag != 0,
    };
    session_personal_action(&context);
}
