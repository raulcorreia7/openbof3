#include "session_battle_flow.h"

unsigned battle_flow_party_count(void) {
    return (unsigned)g_Battle.party_count;
}

unsigned battle_flow_selection(void) {
    return (unsigned)g_Battle.selection;
}

unsigned battle_flow_step(void) {
    return (unsigned)g_Battle.phase.step;
}

unsigned battle_flow_substep(void) {
    return (unsigned)g_Battle.phase.sub_step;
}

unsigned battle_flow_options(void) {
    return (unsigned)g_Battle.outcome.options;
}

unsigned battle_flow_result(void) {
    return (unsigned)g_Battle.outcome.result;
}

int battle_flow_encounter_random(void) {
    return BATTLE_IS_RANDOM() ? 1 : 0;
}

int battle_flow_emi_ready(void) {
    return EMI_IsReady() != 0;
}

int battle_flow_pad_pressed(void) {
    return g_PadStates[0].pressed != 0u;
}

int battle_flow_window_effect_idle(void) {
    return WINDOW_EFFECT_IDLE() != 0;
}

int battle_flow_slot_blocked(unsigned slot) {
    return Battle_SlotIsBlocked(slot) != 0u;
}

int battle_flow_dragon_form_action(unsigned index) {
    u32 flags;

    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0;
    flags = g_Game.members[index].u.turn.action_flags.value;
    return ((flags & BATTLER_ACTION_DRAGON_FORM_QUEUED) != 0u) ||
                   ((flags & BATTLER_ACTION_DRAGON_FORM) != 0u)
               ? 1
               : 0;
}

int battle_flow_form_effect_playing(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0;
    return (g_Game.members[index].u.turn.damage_flags.value & BATTLER_DAMAGE_FORM_EFFECT_PLAYING) != 0u;
}

int battle_flow_member_in_use(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0;
    return ACTOR_IN_USE(g_Game.members[index]) ? 1 : 0;
}

unsigned battle_flow_member_status(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0u;
    return (unsigned)g_Game.members[index].chr.status;
}

unsigned battle_flow_character_id(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0u;
    return (unsigned)g_Game.members[index].chr.character_id;
}

unsigned battle_flow_saved_fatigue(unsigned index) {
    unsigned rec;

    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return 0u;
    rec = g_Game.members[index].character_index;
    if (rec >= ARRAY_COUNT(g_SaveData.characters)) return 0u;
    return (unsigned)g_SaveData.characters[rec].fatigue;
}

unsigned battle_flow_snd_bgm_id(void) {
    return (unsigned)g_SaveData.snd_bgm_id;
}

void battle_flow_set_selection(unsigned selection) {
    g_Battle.selection = (u8)selection;
}

void battle_flow_set_step(unsigned step) {
    g_Battle.phase.step = (u8)step;
}

void battle_flow_set_substep(unsigned substep) {
    g_Battle.phase.sub_step = (u8)substep;
}

void battle_flow_set_result(unsigned result) {
    g_Battle.outcome.result = (u8)result;
}

void battle_flow_set_panel_mode(unsigned mode) {
    g_UIPanelMode = (u8)mode;
}

void battle_flow_set_ui_mode(unsigned mode) {
    g_Battle.ui_mode = (u8)mode;
}

void battle_flow_set_area_draw_flags(unsigned flags) {
    g_AreaDrawFlags = (u8)flags;
}

void battle_flow_set_event_flags(unsigned flags) {
    g_Battle.outcome.event_flags = (u8)flags;
}

void battle_flow_set_phase_ui(unsigned mode, unsigned step) {
    BATTLE_SET_PHASE_UI((u8)mode, (u8)step);
}

void battle_flow_increment_entry_substep(void) {
    u16 count = g_GameEntrySubstate;

    g_GameEntrySubstate = (u16)(count + 1u);
}

void battle_flow_clear_action_lock(void) {
    g_Battle.action_lock = 0u;
}

void battle_flow_clear_queued_forms(void) {
    unsigned index;

    for (index = 0u; index < BATTLE_PARTY_CHARACTERS_COUNT; index++) {
        s_BattleBattlerTemplates[index].u.turn.action_flags.value &= ~BATTLER_ACTION_DRAGON_FORM_QUEUED;
    }
}

void battle_flow_alloc_battler_effect(unsigned index, unsigned effect_id) {
    u8 slot;

    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    slot = (u8)Battle_AllocEffect(BATTLE_EFFECT_MODE_BATTLER, effect_id);
    g_BattleEffects[slot].target.party = &g_Game.members[index];
}

void battle_flow_mark_form_effect_playing(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    g_Game.members[index].u.turn.damage_flags.value |= BATTLER_DAMAGE_FORM_EFFECT_PLAYING;
}

void battle_flow_select_party_work(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    SELF_SET(&g_Game.members[index]);
}

void battle_flow_egg_restore(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    g_Game.members[index].chr.hp = g_Game.members[index].chr.stats.max_hp;
    g_Game.members[index].chr.ap = g_Game.members[index].chr.stats.max_ap;
    g_Game.members[index].chr.willpower = g_Game.members[index].chr.stats.willpower;
}

void battle_flow_cure_status(unsigned index, unsigned mask) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    (void)Battle_CureStatus((u8)index, (u16)mask);
}

void battle_flow_palette_free(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    GFX_PaletteFreeFadeTarget(&g_Game.members[index]);
}

void battle_flow_restore_queued_item(unsigned index) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    Battle_RestoreQueuedItem(index);
}

void battle_flow_set_member_mode(unsigned index, unsigned mode) {
    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    g_Game.members[index].header.mode = (u8)mode;
}

void battle_flow_stop_all_sequences(void) {
    SND_SeqStopAll();
}

void battle_flow_play_sequence(unsigned slot, unsigned sequence, unsigned volume, unsigned pan) {
    SND_SeqPlay((u16)slot, (s32)sequence, (s32)volume, (s32)pan);
}

void battle_flow_open_panel(void) {
    Battle_OpenPanel();
}

void battle_flow_play_victory_se(void) {
    Battle_PlayVictorySE();
}

void battle_flow_set_defeat_message(void) {
    Battle_SetSlotEvent(0, 2, 0, 0, 255, UI_MessageGetText(BATTLE_TEXT_PARTY_WIPED_OUT));
}

void battle_flow_choose_ending(void) {
    g_BattleChooseEndingHook();
}

void battle_flow_set_bank_layout(unsigned layout) {
    SND_SetBankLayout(layout);
}

void battle_flow_load_result_archive(int archive) {
    if (archive == BATTLE_FLOW_ARCHIVE_BATTLE_END) EMI_ArchiveLoad(EMI_SLOT_BATL_END);
    if (archive == BATTLE_FLOW_ARCHIVE_BATTLE_OVERLAY) EMI_ArchiveLoad(EMI_SLOT_BATL_OVR);
}

void battle_flow_restage_party_script(unsigned index) {
    PartyMember* work;
    u16 half;

    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    work = &g_Game.members[index];
    half = work->script_pc;
    SELF_SET(work);
    Script_Stage(work->script_record, (u16)(half - 2u), MEM_PTR(u8, BATTLE_SCRIPT_TABLE), 0x1800);
}

void battle_flow_load_party_family(void) {
    EMI_ArchiveLoadFamily(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK, EMI_FAMILY_PL);
}

void battle_flow_reload_area_archive(void) {
    g_EmiStreamFlags |= 0x20u;
    EMI_ArchiveLoad(g_GameArea.area_id + EMI_SLOT_AREA);
}

void battle_flow_save_member_stats(unsigned index) {
    Battle_SaveMemberStats(index);
}

void battle_flow_reset_panel_tasks(void) {
    UI_PanelResetTasks();
}

void battle_flow_load_field_text_archive(void) {
    EMI_ArchiveLoad(EMI_SLOT_AFLDKWA);
}

void battle_flow_end_hook(void) {
    g_Battle.end_hook();
}

void battle_flow_restore_bgm(unsigned action, unsigned stream_flags) {
    u8 sep_slot;
    u8 state;
    u8 sequence;
    u16 template_id;

    if (action >= BGM_TRACK_COUNT) return;
    sep_slot = g_BGMTracks[action].sep_slot;
    state = g_EmiStreamFlags;
    g_EmiPendingSepSlot = sep_slot;
    sequence = g_BGMTracks[action].sequence;
    g_EmiStreamFlags = (u8)(state | (u8)stream_flags);
    g_EmiPendingSequence = sequence;
    template_id = g_BGMTracks[action].bank_slot;
    g_Battle.step_counter = template_id;
    EMI_ArchiveLoad(template_id);
}

void battle_flow_clear_enemy_battlers(void) {
    Battle_ClearEnemyBattlers();
}

void battle_flow_clear_effect_slots(void) {
    Battle_ClearEffectSlots();
}

void battle_flow_recover_ko_member(unsigned index, unsigned hp, unsigned willpower, unsigned fatigue) {
    unsigned rec;

    if (index >= BATTLE_PARTY_CHARACTERS_COUNT) return;
    rec = g_Game.members[index].character_index;
    if (rec >= ARRAY_COUNT(g_SaveData.characters)) return;
    g_SaveData.characters[rec].hp = (u16)hp;
    g_SaveData.characters[rec].willpower = (u8)willpower;
    g_SaveData.characters[rec].fatigue = (u8)fatigue;
    g_SaveData.characters[rec].status &= ~STATUS_KO;
    g_SaveData.characters[rec].party_flags &= 0xFBu;
    Char_RebuildStats(&g_SaveData.characters[rec]);
}

void battle_flow_copy_characters_to_members(void) {
    Battle_CopyCharactersToMembers();
}

MATCH void Battle_ResultFormEndBegin(void) {
    session_battle_flow_result_form_end_begin();
}

MATCH void Battle_ResultFormEndSpawn(void) {
    session_battle_flow_result_form_end_spawn();
}

MATCH void Battle_LoadEndOverlay(void) {
    session_battle_flow_load_end_overlay();
}

MATCH void Battle_ResultVictoryStart(void) {
    session_battle_flow_result_victory_start();
}

MATCH void Battle_ResultVictoryWait(void) {
    session_battle_flow_result_victory_wait();
}

MATCH void Battle_ResultDefeatStart(void) {
    session_battle_flow_result_defeat_start();
}

MATCH void Battle_ResultDefeatWait(void) {
    session_battle_flow_result_defeat_wait();
}

MATCH void Battle_ReloadPartySprites(void) {
    session_battle_flow_reload_party_sprites();
}

MATCH void Battle_ReloadAreaAudio(void) {
    session_battle_flow_reload_area_audio();
}

MATCH void Battle_WaitAreaReload(void) {
    session_battle_flow_wait_area_reload();
}

MATCH void Battle_ReloadFieldText(void) {
    session_battle_flow_reload_field_text();
}

MATCH void Battle_ReloadMusicBank(void) {
    session_battle_flow_reload_music_bank();
}

MATCH void Battle_WriteBackParty(void) {
    session_battle_flow_write_back_party();
}

MATCH void Battle_ResultWaitWindow(void) {
    session_battle_flow_result_wait_window();
}
