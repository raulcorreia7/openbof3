#include "session_damage_numbers.h"

MATCH static void Battle_DrawRollingDigits(u8 palette) {
    DamageNumbersGlyphInput input;
    DamageNumbersGlyph glyph;
    s8 digit_index;
    s16 digit;

    digit = session_damage_numbers_rolling_advance((s16)g_BattleActiveEffect->depth);
    g_BattleActiveEffect->depth = (u16)digit;
    digit_index = (s8)g_BattleActiveEffect->timer;
    if (digit_index >= 0) {
        do {
            input.digit = digit;
            input.index = digit_index;
            input.x = (u16)COORD_INT(g_BattleActiveEffect->pos.x);
            input.y = COORD_INT(g_BattleActiveEffect->pos.y);
            input.palette = palette;
            glyph = session_damage_numbers_rolling_glyph(input);
            Battle_DrawNumber(glyph.x, glyph.y, glyph.palette, glyph.value);
        } while (--digit_index >= 0);
    }
}

static void damage_number_finish(void) {
    u8 index = g_BattleActiveEffect->target.party->slot;
    if (index < BATTLE_PARTY_CHARACTERS_COUNT) {
        g_Game.members[index].u.turn.damage_flags.value &= ~BATTLER_DAMAGE_NUMBER;
    } else if (index < COMBATANT_COUNT) {
        ENEMY_COMBATANT(index).turn.damage_flags.value &= ~BATTLER_DAMAGE_NUMBER;
    }
    Effect_Reset();
}

MATCH void Battle_UpdateDamageNumber(void) {
    DamageNumbersViewInput input;
    DamageNumbersDrawPlan plan;

    switch (g_BattleActiveEffect->header.mode) {
    case 0: Battle_StartDamageNumber(); break;
    case 1: Battle_HoldDamageNumber(); break;
    case 2: Battle_RiseDamageNumber(); break;
    case 3: Battle_BounceDamageNumber(); break;
    case 4: Battle_EndDamageNumber(); break;
    default:
        damage_number_finish();
        return;
    }
    if (ACTOR_IN_USE(*SELF(PartyMember))) {
        input.label = g_BattleActiveEffect->detail.label;
        input.mode = g_BattleActiveEffect->header.mode;
        input.x = COORD_INT(g_BattleActiveEffect->pos.x);
        input.y = COORD_INT(g_BattleActiveEffect->pos.y);
        input.palette = g_BattleActiveEffect->palette;
        input.value = g_BattleActiveEffect->target_index.capture_count;
        plan = session_damage_numbers_view(input);
        switch (plan.kind) {
        case DAMAGE_NUMBERS_DRAW_ROLLING:
            Battle_DrawRollingDigits(plan.palette);
            break;
        case DAMAGE_NUMBERS_DRAW_NUMBER:
            Battle_DrawNumber(plan.x, plan.y, plan.palette, plan.value);
            break;
        case DAMAGE_NUMBERS_DRAW_LABEL:
            Battle_DrawDamageLabel((s32)plan.x, (s32)plan.y, (s32)plan.palette, plan.label);
            break;
        default:
            break;
        }
    }
}

MATCH void Battle_StartDamageNumber(void) {
    BattleEffect* slot;
    BattleEffect* current;
    PartyMember* source;
    DamageNumbersStartInput input;
    DamageNumbersStartResult result;
    s16 type;
    u8 member;

    slot = g_BattleActiveEffect;
    source = slot->target.party;
    input.screen_x = source->screen_x.value;
    input.screen_y = source->screen_y.value;
    if (source->slot < BATTLE_PARTY_CHARACTERS_COUNT) {
        input.panel_offset_x = g_BattlePanelOffsets[source->script_section.value][source->facing].x;
        input.panel_offset_y = g_BattlePanelOffsets[source->script_section.value][source->facing].y;
    } else {
        type = source->slot - BATTLE_PARTY_CHARACTERS_COUNT;
        input.panel_offset_x = g_BattleEnemyBattlers[type].panel_offset_x;
        input.panel_offset_y = g_BattleEnemyBattlers[type].panel_offset_y;
    }
    input.lower_by_nine = slot->param.vars == 1;
    input.target_index = slot->target_index.target_index;
    input.mode = slot->header.mode;
    result = session_damage_numbers_start(input);

    slot = g_BattleActiveEffect;
    COORD_INT(slot->pos.x) = result.x;
    COORD_INT(slot->pos.y) = result.y;
    current = g_BattleActiveEffect;
    member = current->target.party->slot;
    if (member < BATTLE_PARTY_CHARACTERS_COUNT) {
        g_Game.members[member].u.turn.damage_flags.value |= BATTLER_DAMAGE_NUMBER;
    } else {
        ENEMY_COMBATANT(member).turn.damage_flags.value |= BATTLER_DAMAGE_NUMBER;
    }
    g_BattleActiveEffect->timer = result.timer;
    g_BattleActiveEffect->arg.count = result.count;
    g_BattleActiveEffect->depth = result.depth;
    g_BattleActiveEffect->header.mode = result.mode;
}

MATCH void Battle_HoldDamageNumber(void) {
    DamageNumbersHoldInput input;
    DamageNumbersHoldResult result;

    input.count = g_BattleActiveEffect->arg.count;
    input.mode = g_BattleActiveEffect->header.mode;
    result = session_damage_numbers_hold(input);
    g_BattleActiveEffect->arg.count = result.count;
    if (result.advance) {
        g_BattleActiveEffect->header.mode = result.mode;
    }
}

MATCH void Battle_RiseDamageNumber(void) {
    DamageNumbersRiseInput input;
    DamageNumbersRiseResult result;

    input.pos_y = g_BattleActiveEffect->pos.y.fixed;
    input.pos_x_int = COORD_INT(g_BattleActiveEffect->pos.x);
    input.count = g_BattleActiveEffect->arg.count;
    input.mode = g_BattleActiveEffect->header.mode;
    result = session_damage_numbers_rise(input);
    g_BattleActiveEffect->pos.y.fixed = result.pos_y;
    g_BattleActiveEffect->arg.count = result.count;
    if (result.advance) {
        g_BattleActiveEffect->header.mode = result.mode;
        g_BattleActiveEffect->vars[0] = result.vars0;
        g_BattleActiveEffect->vars[1] = result.vars1;
        g_BattleActiveEffect->vars[4] = result.anchor_y;
        g_BattleActiveEffect->vars[3] = result.anchor_x;
    }
}

MATCH void Battle_BounceDamageNumber(void) {
    DamageNumbersBounceInput input;
    DamageNumbersBounceResult result;

    input.pos_x = g_BattleActiveEffect->pos.x.fixed;
    input.pos_y = g_BattleActiveEffect->pos.y.fixed;
    input.anchor_x = g_BattleActiveEffect->vars[3];
    input.anchor_y = g_BattleActiveEffect->vars[4];
    input.vx = g_BattleActiveEffect->vars[0];
    input.vy = g_BattleActiveEffect->vars[1];
    input.mode = g_BattleActiveEffect->header.mode;
    result = session_damage_numbers_bounce(input);
    if (result.advance) {
        g_BattleActiveEffect->arg.count = result.count;
        g_BattleActiveEffect->header.mode = result.mode;
    } else {
        g_BattleActiveEffect->pos.x.fixed = result.pos_x;
        g_BattleActiveEffect->pos.y.fixed = result.pos_y;
        g_BattleActiveEffect->vars[1] = result.vy;
    }
}

MATCH void Battle_EndDamageNumber(void) {
    DamageNumbersEndInput input;
    DamageNumbersEndResult result;

    input.count = g_BattleActiveEffect->arg.count;
    result = session_damage_numbers_end(input);
    g_BattleActiveEffect->arg.count = result.count;
    if (result.finish) damage_number_finish();
}
