#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Battle/03 result and field-return flow. Decisions and per-world tuning live
// here; the adapter supplies concrete callbacks for provider state and effects.
struct BattleFlow {
    static constexpr u16 kStatusConfused = 1u << 5;
    static constexpr u16 kStatusPoisoned = 1u << 7;
    static constexpr u16 kStatusEgg = 1u << 11;
    static constexpr u16 kStatusKo = 1u << 14;
    static constexpr u16 kStatusCureMask = static_cast<u16>(~(kStatusKo | kStatusPoisoned | kStatusConfused));

    static constexpr u8 kOptionKeepBgm = 1u << 6;
    static constexpr u8 kResultDefeat = 1u << 0;
    static constexpr u8 kResultVictory = 1u << 1;
    static constexpr u8 kResultNoBgm = 1u << 3;
    static constexpr u8 kResultMusicFlag = 1u << 4;

    static constexpr u8 kModeEntrance = 0;
    static constexpr u64 kPartySlots = 3;
    static constexpr u64 kCharacterRei = 4;
    static constexpr u8 kNoBgmTrack = 0xFF;
    static constexpr u8 kResultStepEnd = 1;
    static constexpr u8 kResultStepOverlay = 2;

    enum class Archive : u8 { None, BattleEnd, BattleOverlay };

    struct FormEffect {
        u8 effect_id{};
        bool clear_queued{};

        friend constexpr bool operator==(const FormEffect&, const FormEffect&) noexcept = default;
    };

    FormEffect (*form_effect)(u64 character_id) noexcept = [](u64 character_id) noexcept -> FormEffect {
        if (character_id == kCharacterRei) return {11u, false};
        return {12u, true};
    };

    u8 (*result_step)(u8 result, u8 current_step) noexcept = [](u8 result, u8 current_step) noexcept -> u8 {
        u8 step = current_step;
        if ((result & kResultDefeat) != 0u) step = kResultStepOverlay;
        if ((result & kResultVictory) != 0u) step = kResultStepEnd;
        return step;
    };

    Archive (*result_archive)(u8 step) noexcept = [](u8 step) noexcept -> Archive {
        if (step == kResultStepEnd) return Archive::BattleEnd;
        if (step == kResultStepOverlay) return Archive::BattleOverlay;
        return Archive::None;
    };

    u8 (*bgm_stream_flags)(u8 result) noexcept = [](u8 result) noexcept -> u8 {
        return (result & kResultMusicFlag) != 0u ? 0x60u : 0x20u;
    };

    u32 ko_hp{1};
    u32 ko_willpower{1};
    u32 ko_fatigue_limit{5};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return form_effect && result_step && result_archive && bgm_stream_flags;
    }

    template <class Boundary> void form_end_begin(Boundary& b) const noexcept {
        const u8 next = static_cast<u8>(b.substep() + 1u);
        b.set_panel_mode(0u);
        b.set_selection(0u);
        b.set_substep(next);
    }

    template <class Boundary> void form_end_spawn(Boundary& b) const noexcept {
        u64 cursor = b.selection();
        const u64 count = b.party_count();
        if (cursor < count) {
            do {
                if (!b.slot_blocked(cursor) && b.dragon_form_action(cursor)) {
                    b.mark_form_effect_playing(cursor);
                    const FormEffect effect = form_effect(b.character_id(cursor));
                    if (effect.clear_queued) b.clear_queued_forms();
                    b.alloc_battler_effect(cursor, effect.effect_id);
                    b.set_selection(cursor + 1u);
                    b.set_substep(static_cast<u8>(b.substep() + 1u));
                    return;
                }
                ++cursor;
            } while (cursor < count);
            b.set_selection(cursor);
        }
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void load_end_overlay(Boundary& b) const noexcept {
        const u64 count = b.party_count();
        for (u64 i = 0u; i < count; ++i) {
            if (b.form_effect_playing(i)) return;
        }
        if (b.selection() != count) {
            b.set_substep(static_cast<u8>(b.substep() - 1u));
            return;
        }

        if ((b.result() & kResultDefeat) == 0u) {
            u64 i = 0u;
            if (i < b.selection()) {
                do {
                    b.select_party_work(i);
                    if ((b.member_status(i) & kStatusEgg) != 0u) {
                        b.egg_restore(i);
                        b.cure_status(i, static_cast<u16>(b.member_status(i) & ~kStatusKo));
                    }
                    b.cure_status(i, static_cast<u16>(b.member_status(i) & kStatusCureMask));
                    b.palette_free(i);
                    b.restore_queued_item(i);
                    ++i;
                } while (i < b.party_count());
            }
            b.clear_action_lock();
        }

        if (b.encounter_random()) b.set_step(result_step(b.result(), b.step()));
        b.choose_ending();
        b.set_bank_layout(0u);
        const Archive archive = result_archive(b.step());
        if (archive != Archive::None) b.load_result_archive(archive);
        b.set_substep(0u);
    }

    template <class Boundary> void result_victory_start(Boundary& b) const noexcept {
        for (u64 i = 0u; i < kPartySlots; ++i) {
            if (b.member_in_use(i)) b.set_member_mode(i, 2u);
        }
        if ((b.options() & kOptionKeepBgm) == 0u) {
            b.stop_all_sequences();
            b.play_sequence(0u, 1u, 0x64u, 0x64u);
        }
        b.open_panel();
        b.play_victory_se();
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void result_victory_wait(Boundary& b) const noexcept {
        if (b.emi_ready() && b.pad_pressed()) b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void result_defeat_start(Boundary& b) const noexcept {
        if ((b.options() & kOptionKeepBgm) == 0u) {
            b.stop_all_sequences();
            b.play_sequence(0u, 2u, 0x64u, 0x64u);
        }
        b.open_panel();
        b.set_defeat_message();
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void result_defeat_wait(Boundary& b) const noexcept {
        if (b.emi_ready()) b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void reload_party_sprites(Boundary& b) const noexcept {
        const u64 count = b.party_count();
        for (u64 i = 0u; i < count; ++i) {
            if (b.form_effect_playing(i)) return;
        }
        if (b.selection() != count) {
            b.set_substep(static_cast<u8>(b.substep() - 1u));
            return;
        }
        b.set_bank_layout(0u);
        for (u64 i = 0u; i < count; ++i) {
            b.cure_status(i, static_cast<u16>(b.member_status(i) & kStatusCureMask));
            b.palette_free(i);
        }
        for (u64 i = 0u; i < count; ++i) {
            if (b.member_in_use(i)) b.restage_party_script(i);
        }
        b.load_party_family();
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void reload_area_audio(Boundary& b) const noexcept {
        if (!b.emi_ready()) return;
        b.reload_area_archive();
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void wait_area_reload(Boundary& b) const noexcept {
        if (!b.emi_ready()) return;
        b.set_step(4u);
        b.set_substep(0u);
    }

    template <class Boundary> void reload_field_text(Boundary& b) const noexcept {
        b.save_member_stats(0u);
        b.save_member_stats(1u);
        b.save_member_stats(2u);
        b.reset_panel_tasks();
        b.load_field_text_archive();
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void reload_music_bank(Boundary& b) const noexcept {
        if (!b.emi_ready()) return;
        b.end_hook();
        if ((b.options() & kOptionKeepBgm) == 0u) {
            b.stop_all_sequences();
            const u8 action = b.snd_bgm_id();
            if (action != kNoBgmTrack) {
                const u8 flags = bgm_stream_flags(b.result());
                b.restore_bgm(action, flags);
            } else {
                b.set_result(static_cast<u8>(b.result() | kResultNoBgm));
            }
        }
        b.set_substep(static_cast<u8>(b.substep() + 1u));
    }

    template <class Boundary> void write_back_party(Boundary& b) const noexcept {
        b.clear_enemy_battlers();
        b.clear_effect_slots();
        const u64 count = b.party_count();
        for (u64 i = 0u; i < count; ++i) {
            if ((b.member_status(i) & kStatusKo) != 0u) {
                const u32 fatigue = b.saved_fatigue(i);
                const u32 next = fatigue < ko_fatigue_limit ? fatigue + 1u : fatigue;
                b.recover_ko_member(i, ko_hp, ko_willpower, next);
            }
        }
        b.copy_characters_to_members();
        b.set_event_flags(0u);
        b.set_phase_ui(kModeEntrance, 0u);
        b.set_ui_mode(0u);
        b.increment_entry_substep();
    }

    template <class Boundary> void result_wait_window(Boundary& b) const noexcept {
        if (!b.window_effect_idle()) return;
        const u8 next = static_cast<u8>(b.substep() - 1u);
        b.set_area_draw_flags(0u);
        b.set_substep(next);
    }
};

} // namespace bof3
