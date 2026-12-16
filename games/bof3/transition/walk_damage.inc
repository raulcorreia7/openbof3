#include "walk_dispatch.h"

// The imported half-tile grid rounds with a small forward bias.
static s32 floor_align(s32 coordinate) {
    return (s32)(((u32)coordinate + 0x4800u) & ~0x7fffu);
}

unsigned floor_prepare(void) {
    if (SELF(Actor)->tint.rgb.flags) {
        GFX_PaletteLoad(GAME_PALETTE_STAGE + (SELF(Actor)->vars[2] << 6), 0);
        SELF(Actor)->header.flags &= ~ACTOR_FLAG_SEMI_TRANSPARENT;
        SELF(Actor)->tint.rgb.flags = 0;
        ACTOR_CLEAR_TINT();
    }
    Actor* actor = SELF(Actor);
    actor->header.flags &= ~ACTOR_FLAG_HIDDEN;
    if ((actor->pos.x.fixed | actor->pos.y.fixed) & 0x7fff) {
        actor->pos.x.fixed = floor_align(actor->pos.x.fixed);
        actor->pos.y.fixed = floor_align(actor->pos.y.fixed);
        const s16 z = (s16)Area_HeightReadStep(actor->pos.x.fixed, actor->pos.y.fixed, actor->direction);
        COORD_INT(SELF(Actor)->pos.z) = z;
        if (!SELF(Actor)->vars[2]) {
            g_AreaCamera.scroll_x.fixed = SELF(Actor)->pos.x.fixed;
            g_AreaCamera.scroll_y.fixed = SELF(Actor)->pos.y.fixed;
            Area_InitMapRenderer();
        }
    }
    return SELF(Actor)->direction;
}

unsigned floor_probe(unsigned facing) {
    SELF(Actor)->direction = (u8)facing;
    return (u8)Party_GetWalkType();
}
int floor_occupied(void) { return (u8)Area_GetActorFacingStepX(); }
void floor_clear(int cancel) {
    if (cancel) SELF(Actor)->timer = 0;
    Actor_ClearVelocity();
}
void floor_begin(void) { Area_RunWalk(); }
unsigned floor_debit(void) { return --SELF(Actor)->timer; }
void floor_move(void) { Actor_Move(); }
void floor_apply(void) { Party_FloorDamageApply(SELF(Actor)->param.value); }
void floor_flash(unsigned facing, unsigned ticks) {
    SELF(Actor)->direction = (u8)facing;
    SELF(Actor)->counter = (u8)ticks;
    Script_Request(SELF(Actor)->direction);
    SND_SEPlay(EMI_SE_ID(SND_BANK_COMMON, 8));
    SELF(Actor)->vars[0]++;
}
unsigned floor_moving(void) { return SELF(Actor)->timer; }
unsigned floor_remaining(void) { return SELF(Actor)->counter; }
void floor_display(unsigned remaining, int hidden, int finished) {
    Actor* actor = SELF(Actor);
    actor->counter = (u8)remaining;
    if (hidden) actor->header.flags |= ACTOR_FLAG_HIDDEN;
    else actor->header.flags &= ~ACTOR_FLAG_HIDDEN;
    if (finished) {
        actor->header.mode = 1;
        actor->header.step = 0;
        actor->vars[0] = PARTY_FLOOR_DAMAGE_STEP_START;
    }
}

MATCH void Party_FloorDamageRun(void) {
    const u8 step = SELF(Actor)->vars[0];
    if (step == PARTY_FLOOR_DAMAGE_STEP_START || step == PARTY_FLOOR_DAMAGE_STEP_BLINK)
        session_floor_reaction(step == PARTY_FLOOR_DAMAGE_STEP_BLINK);
}
