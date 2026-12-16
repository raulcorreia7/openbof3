#include "plchar.h"

#include <bof3/personal_actions.hpp>

#include <iterator>

namespace {
constexpr bof3::CharacterForm decode_form(uint8_t form) noexcept {
    return form <= static_cast<uint8_t>(bof3::CharacterForm::None) ? static_cast<bof3::CharacterForm>(form)
                                                                   : bof3::CharacterForm::None;
}
} // namespace

uint8_t session_plchar_form(unsigned overlay_index, unsigned script_section) {
    // Only the disc adapter addresses character forms by image and script section.
    static constexpr uint8_t forms[][3] = {
#include "plchar_forms.inc"
    };
    if (overlay_index >= std::size(forms) || script_section >= std::size(forms[0]))
        return static_cast<uint8_t>(bof3::CharacterForm::None);
    return forms[overlay_index][script_section];
}

PlCharRouteMeta session_plchar_route_meta(uint8_t form) {
    const auto profile = bof3::PersonalActionRules::route_profile(decode_form(form));
    return {static_cast<uint8_t>(profile.kind), static_cast<uint8_t>(profile.finish)};
}

PlCharActionMeta session_plchar_action_meta(uint8_t form) {
    const auto profile = bof3::PersonalActionRules::action_profile(decode_form(form));
    return {static_cast<uint8_t>(profile.kind),
            profile.cue_scale,
            profile.windup_ticks,
            static_cast<uint8_t>(profile.adult_height_check ? 1 : 0),
            static_cast<uint8_t>(profile.has_cue ? 1 : 0),
            static_cast<uint8_t>(profile.has_clearance_check ? 1 : 0),
            static_cast<uint8_t>(profile.clear_rotation_on_unused ? 1 : 0)};
}

PlCharTurnStartResult session_plchar_start_turn(uint8_t form, uint8_t direction, uint8_t scenario_id, int cedar_flag_16,
                                                unsigned field_party_count, int area_is_shop) {
    const auto start = bof3::PersonalActionRules::start_route_turn(
        decode_form(form), direction, scenario_id, cedar_flag_16 != 0, field_party_count, area_is_shop != 0);
    return {static_cast<uint8_t>(start.clear_mode ? 1 : 0), start.target_facing, start.arrival_script, start.timer};
}

PlCharTurnStepResult session_plchar_advance_turn(uint8_t form, uint8_t direction, uint8_t target, uint8_t timer,
                                                 int8_t turn_delta, uint8_t ryu_script) {
    const auto step = bof3::PersonalActionRules::advance_route_turn(decode_form(form), direction, target, timer,
                                                                    turn_delta, ryu_script);
    return {static_cast<uint8_t>(step.action),
            step.direction,
            step.timer,
            step.script,
            step.begin_code,
            static_cast<uint8_t>(step.advance_step ? 1 : 0)};
}

uint8_t session_plchar_snap_odd_back(uint8_t direction) {
    return bof3::PersonalActionRules::snap_odd_back(direction);
}

uint8_t session_plchar_facing_script_id(uint8_t direction, uint8_t base) {
    return bof3::PersonalActionRules::facing_script_id(direction, base);
}

int session_plchar_step_too_high(int has_cell, int dist) {
    return bof3::PersonalActionRules::step_is_too_high(has_cell != 0, dist) ? 1 : 0;
}

int session_plchar_clearance_blocked(int has_cell, int dist, int actor_z, int cell_z) {
    return bof3::PersonalActionRules::clearance_is_blocked(has_cell != 0, dist, actor_z, cell_z) ? 1 : 0;
}

int session_plchar_cell_blocks_kick(int cell) {
    return bof3::PersonalActionRules::cell_blocks_kick(cell) ? 1 : 0;
}

uint8_t session_plchar_classify_kick_cell(int cell) {
    return static_cast<uint8_t>(bof3::PersonalActionRules::classify_kick_cell(cell));
}

int session_plchar_kick_debris_bonus(unsigned roll) {
    return bof3::PersonalActionRules::kick_debris_bonus(roll) ? 1 : 0;
}

uint8_t session_plchar_kick_berry_outcome(unsigned roll) {
    return static_cast<uint8_t>(bof3::PersonalActionRules::kick_berry_outcome(roll));
}

PlCharPaletteStepResult session_plchar_palette_step(uint8_t param_value) {
    const auto step = bof3::PersonalActionRules::evaluate_palette_script(param_value);
    return {static_cast<uint8_t>(step.load_palette ? 1 : 0), step.next_param, static_cast<uint8_t>(step.action)};
}

uint8_t session_plchar_link_poll(uint8_t option_flags, int anim_done, int slot_free) {
    return static_cast<uint8_t>(
        bof3::PersonalActionRules::evaluate_link_poll(option_flags, anim_done != 0, slot_free != 0));
}

uint8_t session_plchar_garr_pause(uint8_t timer) {
    return static_cast<uint8_t>(bof3::PersonalActionRules::evaluate_garr_pause(timer));
}

uint8_t session_plchar_release_spawned(int anim_done, uint8_t counter) {
    return static_cast<uint8_t>(bof3::PersonalActionRules::evaluate_release_spawned(anim_done != 0, counter));
}

PlCharSpawnMeta session_plchar_spawn_meta(int linked) {
    const auto meta = bof3::PersonalActionRules::spawn_params(linked != 0);
    return {meta.z_offset, meta.link};
}
