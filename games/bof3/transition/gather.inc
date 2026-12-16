#include "session_formation.h"

static void GatherReveal(PartyMember* member, unsigned row) {
    const SlotSource state = gather_states[row];
    member->header.flags &= ~ACTOR_FLAG_HIDDEN;
    member->header.mode = state.mode;
    member->header.step = state.step;
    member->sub.sub_step = state.sub_step;
    member->pick.vars = state.vars;
    member->status.field.flags.unsigned_value &= ~2;
}

static void GatherDrop(void) {
    Script_Request(SELF(Actor)->direction == FACING_RIGHT ? 0x3A : 0x3B);
    SELF(Actor)->header.flags &= ~ACTOR_FLAG_HIDDEN;
    COORD_INT(SELF(Actor)->pos.z) = Area_HeightRead(SELF(Actor)->pos.x.fixed, SELF(Actor)->pos.y.fixed) + 2000;
    Actor_ClearVelocity();
    SELF(Actor)->gravity = -8;
    SELF(Actor)->header.mode = 2;
    SELF(Actor)->header.step = PARTY_MOVE_STEP_JUMP;
    SELF(Actor)->vars[0] = PARTY_JUMP_STEP_FALL;
    g_Game.current->status.field.flags.unsigned_value &= ~2;
}

MATCH void Game_GatherUpdate(void) {
    enum { DROP_LINK = 1 << 9 };
    PartyGatherState* gather = &g_Game.gather;
    const unsigned slot = gather->member_index;
    const unsigned size = g_Game.party_size;
    PartyMember* leader = g_Game.members;
    unsigned index;
    if (!gather->active || !size) return;
    if (gather->mode && (size > PARTY_SLOT_COUNT || slot >= PARTY_SLOT_COUNT)) return;
    const unsigned facing = slot < PARTY_SLOT_COUNT ? g_Game.members[slot].facing : 0;
    const struct GatherPlan plan = session_gather(
        (struct GatherFrame){gather->mode,
                             slot,
                             size,
                             g_Game.flags,
                             {leader->pos.x.fixed, leader->pos.y.fixed},
                             {gather->origin_x.fixed, gather->origin_y.fixed},
                             facing == FACING_RIGHT || facing == FACING_DOWN,
                             slot && slot <= PARTY_SLOT_COUNT && g_Game.members[slot - 1].header.mode == 1,
                             leader->header.mode == 1});
    if (!plan.next) return;
    if (plan.land) {
        gather->active = 0;
        g_Game.walk_flags &= ~(DROP_LINK | AREA_WALK_ENTRY_ACTIVE);
        return;
    }
    if (plan.leader) {
        leader->header.flags &= ~ACTOR_FLAG_HIDDEN;
        Party_BattlersClearState(CHAR_INDEX_RYU);
        leader->status.field.flags.unsigned_value &= ~2;
    } else if (plan.followers) {
        for (index = 1; index < size; ++index) {
            const unsigned cursor = slot + index - 1;
            if (index >= PARTY_SLOT_COUNT || cursor >= sizeof(g_Game.flags) * 8) {
                gather->member_index = (u8)cursor;
                return;
            }
            const unsigned bit = BIT(cursor);
            if (g_Game.flags & bit) continue;
            GatherReveal(&g_Game.members[index], plan.row);
            g_Game.walk_flags &= ~bit;
        }
    } else {
        if (slot) g_Game.walk_flags &= ~BIT(slot);
        if (plan.drop) {
            if (slot == 1) g_Game.walk_flags &= ~AREA_WALK_ENTRY_ACTIVE;
            SELF_SET(&g_Game.members[slot]);
            g_Game.current = &g_Game.members[slot];
        } else if (plan.row)
            GatherReveal(&g_Game.members[slot], plan.row);
    }
    gather->member_index = (u8)plan.next;
    if (plan.complete) {
        if (plan.leader || plan.followers)
            Area_CellClearPalette(COORD_INT(gather->origin_x), COORD_INT(gather->origin_y));
        gather->active = 0;
        g_Game.walk_flags &= ~AREA_WALK_ACCEPT_LOCK;
        if (plan.drop) g_Game.walk_flags &= ~(DROP_LINK | AREA_WALK_ENTRY_ACTIVE);
    }
    if (plan.drop) GatherDrop();
}
