#include <bof3/battle_flow.hpp>
#include <bof3/combat_formulas.hpp>

#include "session_battle_flow.h"
#include "session_combat.h"

namespace {

using Policy = bof3::BattleFlow;

const Policy& rules() {
    return session_combat().flow;
}

struct Provider {
    [[nodiscard]] bof3::u64 party_count() const noexcept { return battle_flow_party_count(); }
    [[nodiscard]] bof3::u64 selection() const noexcept { return battle_flow_selection(); }
    [[nodiscard]] bof3::u8 step() const noexcept { return static_cast<bof3::u8>(battle_flow_step()); }
    [[nodiscard]] bof3::u8 substep() const noexcept { return static_cast<bof3::u8>(battle_flow_substep()); }
    [[nodiscard]] bof3::u8 options() const noexcept { return static_cast<bof3::u8>(battle_flow_options()); }
    [[nodiscard]] bof3::u8 result() const noexcept { return static_cast<bof3::u8>(battle_flow_result()); }
    [[nodiscard]] bool encounter_random() const noexcept { return battle_flow_encounter_random() != 0; }
    [[nodiscard]] bool emi_ready() const noexcept { return battle_flow_emi_ready() != 0; }
    [[nodiscard]] bool pad_pressed() const noexcept { return battle_flow_pad_pressed() != 0; }
    [[nodiscard]] bool window_effect_idle() const noexcept { return battle_flow_window_effect_idle() != 0; }
    [[nodiscard]] bool slot_blocked(bof3::u64 slot) const noexcept {
        return battle_flow_slot_blocked(static_cast<unsigned>(slot)) != 0;
    }
    [[nodiscard]] bool dragon_form_action(bof3::u64 index) const noexcept {
        return battle_flow_dragon_form_action(static_cast<unsigned>(index)) != 0;
    }
    [[nodiscard]] bool form_effect_playing(bof3::u64 index) const noexcept {
        return battle_flow_form_effect_playing(static_cast<unsigned>(index)) != 0;
    }
    [[nodiscard]] bool member_in_use(bof3::u64 index) const noexcept {
        return battle_flow_member_in_use(static_cast<unsigned>(index)) != 0;
    }
    [[nodiscard]] bof3::u16 member_status(bof3::u64 index) const noexcept {
        return static_cast<bof3::u16>(battle_flow_member_status(static_cast<unsigned>(index)));
    }
    [[nodiscard]] bof3::u64 character_id(bof3::u64 index) const noexcept {
        return battle_flow_character_id(static_cast<unsigned>(index));
    }
    [[nodiscard]] bof3::u32 saved_fatigue(bof3::u64 index) const noexcept {
        return battle_flow_saved_fatigue(static_cast<unsigned>(index));
    }
    [[nodiscard]] bof3::u8 snd_bgm_id() const noexcept { return static_cast<bof3::u8>(battle_flow_snd_bgm_id()); }

    void set_selection(bof3::u64 value) noexcept { battle_flow_set_selection(static_cast<unsigned>(value)); }
    void set_step(bof3::u8 value) noexcept { battle_flow_set_step(value); }
    void set_substep(bof3::u8 value) noexcept { battle_flow_set_substep(value); }
    void set_result(bof3::u8 value) noexcept { battle_flow_set_result(value); }
    void set_panel_mode(bof3::u32 value) noexcept { battle_flow_set_panel_mode(value); }
    void set_ui_mode(bof3::u32 value) noexcept { battle_flow_set_ui_mode(value); }
    void set_area_draw_flags(bof3::u32 value) noexcept { battle_flow_set_area_draw_flags(value); }
    void set_event_flags(bof3::u32 value) noexcept { battle_flow_set_event_flags(value); }
    void set_phase_ui(bof3::u8 mode, bof3::u8 step) noexcept { battle_flow_set_phase_ui(mode, step); }
    void increment_entry_substep() noexcept { battle_flow_increment_entry_substep(); }
    void clear_action_lock() noexcept { battle_flow_clear_action_lock(); }
    void clear_queued_forms() noexcept { battle_flow_clear_queued_forms(); }
    void alloc_battler_effect(bof3::u64 index, bof3::u8 effect_id) noexcept {
        battle_flow_alloc_battler_effect(static_cast<unsigned>(index), effect_id);
    }
    void mark_form_effect_playing(bof3::u64 index) noexcept {
        battle_flow_mark_form_effect_playing(static_cast<unsigned>(index));
    }
    void select_party_work(bof3::u64 index) noexcept { battle_flow_select_party_work(static_cast<unsigned>(index)); }
    void egg_restore(bof3::u64 index) noexcept { battle_flow_egg_restore(static_cast<unsigned>(index)); }
    void cure_status(bof3::u64 index, bof3::u16 mask) noexcept {
        battle_flow_cure_status(static_cast<unsigned>(index), mask);
    }
    void palette_free(bof3::u64 index) noexcept { battle_flow_palette_free(static_cast<unsigned>(index)); }
    void restore_queued_item(bof3::u64 index) noexcept {
        battle_flow_restore_queued_item(static_cast<unsigned>(index));
    }
    void set_member_mode(bof3::u64 index, bof3::u32 mode) noexcept {
        battle_flow_set_member_mode(static_cast<unsigned>(index), mode);
    }
    void stop_all_sequences() noexcept { battle_flow_stop_all_sequences(); }
    void play_sequence(bof3::u32 slot, bof3::u32 sequence, bof3::u32 volume, bof3::u32 pan) noexcept {
        battle_flow_play_sequence(slot, sequence, volume, pan);
    }
    void open_panel() noexcept { battle_flow_open_panel(); }
    void play_victory_se() noexcept { battle_flow_play_victory_se(); }
    void set_defeat_message() noexcept { battle_flow_set_defeat_message(); }
    void choose_ending() noexcept { battle_flow_choose_ending(); }
    void set_bank_layout(bof3::u32 layout) noexcept { battle_flow_set_bank_layout(layout); }
    void load_result_archive(Policy::Archive archive) noexcept {
        int code = BATTLE_FLOW_ARCHIVE_NONE;
        if (archive == Policy::Archive::BattleEnd) code = BATTLE_FLOW_ARCHIVE_BATTLE_END;
        if (archive == Policy::Archive::BattleOverlay) code = BATTLE_FLOW_ARCHIVE_BATTLE_OVERLAY;
        battle_flow_load_result_archive(code);
    }
    void restage_party_script(bof3::u64 index) noexcept {
        battle_flow_restage_party_script(static_cast<unsigned>(index));
    }
    void load_party_family() noexcept { battle_flow_load_party_family(); }
    void reload_area_archive() noexcept { battle_flow_reload_area_archive(); }
    void save_member_stats(bof3::u32 index) noexcept { battle_flow_save_member_stats(index); }
    void reset_panel_tasks() noexcept { battle_flow_reset_panel_tasks(); }
    void load_field_text_archive() noexcept { battle_flow_load_field_text_archive(); }
    void end_hook() noexcept { battle_flow_end_hook(); }
    void restore_bgm(bof3::u8 action, bof3::u8 stream_flags) noexcept { battle_flow_restore_bgm(action, stream_flags); }
    void clear_enemy_battlers() noexcept { battle_flow_clear_enemy_battlers(); }
    void clear_effect_slots() noexcept { battle_flow_clear_effect_slots(); }
    void recover_ko_member(bof3::u64 index, bof3::u32 hp, bof3::u32 willpower, bof3::u32 fatigue) noexcept {
        battle_flow_recover_ko_member(static_cast<unsigned>(index), hp, willpower, fatigue);
    }
    void copy_characters_to_members() noexcept { battle_flow_copy_characters_to_members(); }
};

} // namespace

extern "C" {

void session_battle_flow_result_form_end_begin(void) {
    Provider provider;
    rules().form_end_begin(provider);
}

void session_battle_flow_result_form_end_spawn(void) {
    Provider provider;
    rules().form_end_spawn(provider);
}

void session_battle_flow_load_end_overlay(void) {
    Provider provider;
    rules().load_end_overlay(provider);
}

void session_battle_flow_result_victory_start(void) {
    Provider provider;
    rules().result_victory_start(provider);
}

void session_battle_flow_result_victory_wait(void) {
    Provider provider;
    rules().result_victory_wait(provider);
}

void session_battle_flow_result_defeat_start(void) {
    Provider provider;
    rules().result_defeat_start(provider);
}

void session_battle_flow_result_defeat_wait(void) {
    Provider provider;
    rules().result_defeat_wait(provider);
}

void session_battle_flow_reload_party_sprites(void) {
    Provider provider;
    rules().reload_party_sprites(provider);
}

void session_battle_flow_reload_area_audio(void) {
    Provider provider;
    rules().reload_area_audio(provider);
}

void session_battle_flow_wait_area_reload(void) {
    Provider provider;
    rules().wait_area_reload(provider);
}

void session_battle_flow_reload_field_text(void) {
    Provider provider;
    rules().reload_field_text(provider);
}

void session_battle_flow_reload_music_bank(void) {
    Provider provider;
    rules().reload_music_bank(provider);
}

void session_battle_flow_write_back_party(void) {
    Provider provider;
    rules().write_back_party(provider);
}

void session_battle_flow_result_wait_window(void) {
    Provider provider;
    rules().result_wait_window(provider);
}

} // extern "C"
