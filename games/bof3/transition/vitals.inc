#include "vitals.h"

static Character* vital_record(u8 index, u8 battle) {
    if (battle) return index < ARRAY_COUNT(g_Game.members) ? &g_Game.members[index].chr : 0;
    return index < ARRAY_COUNT(g_SaveData.characters) ? &g_SaveData.characters[index] : 0;
}

MATCH u32 Char_ClearStatus(u8 index, u16 mask, u8 mode) {
    Character* record = vital_record(index, mode);
    if (!record) return 0;
    const u16 status = (u16)session_vital_clear(record->status, mask);
    if (status == record->status) return 0;
    record->status = status;
    return 1;
}

// Project the imported addition before checking the limit. The world rules
// see a signed change and never have to know the width of the save fields.
static VitalResult vital_update(VitalGauge gauge, VitalAction action, s32 current, s32 limit, s32 amount) {
    const unsigned mask = gauge == VITAL_WILL ? BYTE_MASK : HALF_MASK;
    if (action == VITAL_SPEND) amount = (u16)amount;
    else amount = (s32)(((u32)current + (u32)amount) & mask) - current;
    return session_vital_update(gauge, action, current, limit, amount);
}

static u16 vital_field(VitalGauge gauge, VitalAction action, s32 amount, u8 id) {
    if (id >= ARRAY_COUNT(g_CharSlot)) return 0;
    Character* record = vital_record(g_CharSlot[id], 0);
    if (!record) return 0;
    const u16 current = gauge == VITAL_HP ? record->hp : record->ap;
    const u16 limit = gauge == VITAL_HP ? record->stats.max_hp : record->stats.max_ap;
    const VitalResult result = vital_update(gauge, action, current, limit, amount);
    if (!result.applied) return 0;
    if (gauge == VITAL_HP) {
        record->hp = (u16)result.value;
        // The warning follows the active party member even when the target differs.
        PartyMember* active = g_GameState;
        Character* field = active ? vital_record(active->character_index, 0) : 0;
        if (field) {
            const int low = session_vital_low_hp(action, field->hp, field->stats.max_hp);
            if (action == VITAL_GAIN && !low) {
                field->status &= ~STATUS_LOW_HP;
                active->chr.status &= ~STATUS_LOW_HP;
            } else if (action == VITAL_SPEND && low) {
                field->status |= STATUS_LOW_HP;
                active->chr.status |= STATUS_LOW_HP;
            }
        }
    } else record->ap = (u16)result.value;
    return (u16)(current - result.value);
}

MATCH void Char_HPAdd(s32 amount, u8 char_id) {
    vital_field(VITAL_HP, VITAL_GAIN, amount, char_id);
}

MATCH void Char_APAdd(s32 amount, s32 char_id) {
    vital_field(VITAL_AP, VITAL_GAIN, amount, (u8)char_id);
}

MATCH u16 Char_HPLose(s32 amount, s32 character_id) {
    return vital_field(VITAL_HP, VITAL_SPEND, amount, (u8)character_id);
}

MATCH s32 Char_APSpend(s32 amount, s32 character_id) {
    return vital_field(VITAL_AP, VITAL_SPEND, amount, (u8)character_id);
}

MATCH bool Char_HPRestore(s32 index, s32 amount, s32 mode) {
    Character* record = vital_record((u8)index, (u8)mode);
    if (!record) return false;
    const VitalResult result = vital_update(VITAL_HP, VITAL_RESTORE, record->hp, record->stats.max_hp, amount);
    if (!result.applied) return false;
    record->hp = (u16)result.value;
    if (!session_vital_low_hp(VITAL_RESTORE, record->hp, record->stats.max_hp))
        Char_ClearStatus((u8)index, STATUS_LOW_HP, (u8)mode);
    return true;
}

MATCH s32 Char_APRestore(s32 index, s32 amount, s32 mode) {
    Character* record = vital_record((u8)index, (u8)mode);
    if (!record) return 0;
    const VitalResult result = vital_update(VITAL_AP, VITAL_RESTORE, record->ap, record->stats.max_ap, amount);
    if (result.applied) record->ap = (u16)result.value;
    return result.applied;
}

MATCH s32 Char_RestoreWillpower(s32 index, s32 amount, s32 mode) {
    Character* record = vital_record((u8)index, (u8)mode);
    if (!record) return 0;
    const VitalResult result = vital_update(VITAL_WILL, VITAL_RESTORE, record->willpower, record->stats.willpower, amount);
    if (result.applied) record->willpower = (u8)result.value;
    return result.applied;
}
