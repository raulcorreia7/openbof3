#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum BattleFlowArchive {
    BATTLE_FLOW_ARCHIVE_NONE,
    BATTLE_FLOW_ARCHIVE_BATTLE_END,
    BATTLE_FLOW_ARCHIVE_BATTLE_OVERLAY,
};

void session_battle_flow_result_form_end_begin(void);
void session_battle_flow_result_form_end_spawn(void);
void session_battle_flow_load_end_overlay(void);
void session_battle_flow_result_victory_start(void);
void session_battle_flow_result_victory_wait(void);
void session_battle_flow_result_defeat_start(void);
void session_battle_flow_result_defeat_wait(void);
void session_battle_flow_reload_party_sprites(void);
void session_battle_flow_reload_area_audio(void);
void session_battle_flow_wait_area_reload(void);
void session_battle_flow_reload_field_text(void);
void session_battle_flow_reload_music_bank(void);
void session_battle_flow_write_back_party(void);
void session_battle_flow_result_wait_window(void);

/* Provider reads and effects implemented by the projected battle result unit. */
unsigned battle_flow_party_count(void);
unsigned battle_flow_selection(void);
unsigned battle_flow_step(void);
unsigned battle_flow_substep(void);
unsigned battle_flow_options(void);
unsigned battle_flow_result(void);
int battle_flow_encounter_random(void);
int battle_flow_emi_ready(void);
int battle_flow_pad_pressed(void);
int battle_flow_window_effect_idle(void);
int battle_flow_slot_blocked(unsigned slot);
int battle_flow_dragon_form_action(unsigned index);
int battle_flow_form_effect_playing(unsigned index);
int battle_flow_member_in_use(unsigned index);
unsigned battle_flow_member_status(unsigned index);
unsigned battle_flow_character_id(unsigned index);
unsigned battle_flow_saved_fatigue(unsigned index);
unsigned battle_flow_snd_bgm_id(void);

void battle_flow_set_selection(unsigned selection);
void battle_flow_set_step(unsigned step);
void battle_flow_set_substep(unsigned substep);
void battle_flow_set_result(unsigned result);
void battle_flow_set_panel_mode(unsigned mode);
void battle_flow_set_ui_mode(unsigned mode);
void battle_flow_set_area_draw_flags(unsigned flags);
void battle_flow_set_event_flags(unsigned flags);
void battle_flow_set_phase_ui(unsigned mode, unsigned step);
void battle_flow_increment_entry_substep(void);
void battle_flow_clear_action_lock(void);
void battle_flow_clear_queued_forms(void);
void battle_flow_alloc_battler_effect(unsigned index, unsigned effect_id);
void battle_flow_mark_form_effect_playing(unsigned index);
void battle_flow_select_party_work(unsigned index);
void battle_flow_egg_restore(unsigned index);
void battle_flow_cure_status(unsigned index, unsigned mask);
void battle_flow_palette_free(unsigned index);
void battle_flow_restore_queued_item(unsigned index);
void battle_flow_set_member_mode(unsigned index, unsigned mode);
void battle_flow_stop_all_sequences(void);
void battle_flow_play_sequence(unsigned slot, unsigned sequence, unsigned volume, unsigned pan);
void battle_flow_open_panel(void);
void battle_flow_play_victory_se(void);
void battle_flow_set_defeat_message(void);
void battle_flow_choose_ending(void);
void battle_flow_set_bank_layout(unsigned layout);
void battle_flow_load_result_archive(int archive);
void battle_flow_restage_party_script(unsigned index);
void battle_flow_load_party_family(void);
void battle_flow_reload_area_archive(void);
void battle_flow_save_member_stats(unsigned index);
void battle_flow_reset_panel_tasks(void);
void battle_flow_load_field_text_archive(void);
void battle_flow_end_hook(void);
void battle_flow_restore_bgm(unsigned action, unsigned stream_flags);
void battle_flow_clear_enemy_battlers(void);
void battle_flow_clear_effect_slots(void);
void battle_flow_recover_ko_member(unsigned index, unsigned hp, unsigned willpower, unsigned fatigue);
void battle_flow_copy_characters_to_members(void);

#ifdef __cplusplus
}
#endif
