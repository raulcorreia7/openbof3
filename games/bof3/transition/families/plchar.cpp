#include "plchar.h"

#include <bof3/personal_actions.hpp>
#include <bof3/types.hpp>

#include <iterator>

using bof3::i8;
using bof3::u8;

namespace {
constexpr bof3::CharacterForm decode_form(u8 form) noexcept {
    return form <= static_cast<u8>(bof3::CharacterForm::None) ? static_cast<bof3::CharacterForm>(form)
                                                              : bof3::CharacterForm::None;
}
} // namespace

u8 session_plchar_form(bof3::u32 overlay_index, bof3::u32 script_section) {
    // Only the disc adapter addresses character forms by image and script section.
    static constexpr u8 forms[][3] = {
#include "plchar_forms.inc"
    };
    if (overlay_index >= std::size(forms) || script_section >= std::size(forms[0]))
        return static_cast<u8>(bof3::CharacterForm::None);
    return forms[overlay_index][script_section];
}

PlCharRouteMeta session_plchar_route_meta(u8 form) {
    const auto profile = bof3::PersonalActionRules::route_profile(decode_form(form));
    return {static_cast<u8>(profile.kind), static_cast<u8>(profile.finish)};
}

PlCharActionMeta session_plchar_action_meta(u8 form) {
    const auto profile = bof3::PersonalActionRules::action_profile(decode_form(form));
    return {static_cast<u8>(profile.kind),
            profile.cue_scale,
            profile.windup_ticks,
            static_cast<u8>(profile.adult_height_check ? 1 : 0),
            static_cast<u8>(profile.has_cue ? 1 : 0),
            static_cast<u8>(profile.has_clearance_check ? 1 : 0),
            static_cast<u8>(profile.clear_rotation_on_unused ? 1 : 0)};
}

PlCharTurnStartResult session_plchar_start_turn(u8 form, u8 direction, u8 scenario_id, bof3::i32 cedar_flag_16,
                                                bof3::u32 field_party_count, bof3::i32 area_is_shop) {
    const auto start = bof3::PersonalActionRules::start_route_turn(
        decode_form(form), direction, scenario_id, cedar_flag_16 != 0, field_party_count, area_is_shop != 0);
    return {static_cast<u8>(start.clear_mode ? 1 : 0), start.target_facing, start.arrival_script, start.timer};
}

PlCharTurnStepResult session_plchar_advance_turn(u8 form, u8 direction, u8 target, u8 timer, i8 turn_delta,
                                                 u8 ryu_script) {
    const auto step = bof3::PersonalActionRules::advance_route_turn(decode_form(form), direction, target, timer,
                                                                    turn_delta, ryu_script);
    return {static_cast<u8>(step.action),
            step.direction,
            step.timer,
            step.script,
            step.begin_code,
            static_cast<u8>(step.advance_step ? 1 : 0)};
}

u8 session_plchar_snap_odd_back(u8 direction) {
    return bof3::PersonalActionRules::snap_odd_back(direction);
}

u8 session_plchar_facing_script_id(u8 direction, u8 base) {
    return bof3::PersonalActionRules::facing_script_id(direction, base);
}

bof3::i32 session_plchar_step_too_high(bof3::i32 has_cell, bof3::i32 dist) {
    return bof3::PersonalActionRules::step_is_too_high(has_cell != 0, dist) ? 1 : 0;
}

bof3::i32 session_plchar_clearance_blocked(bof3::i32 has_cell, bof3::i32 dist, bof3::i32 actor_z, bof3::i32 cell_z) {
    return bof3::PersonalActionRules::clearance_is_blocked(has_cell != 0, dist, actor_z, cell_z) ? 1 : 0;
}

bof3::i32 session_plchar_cell_blocks_kick(bof3::i32 cell) {
    return bof3::PersonalActionRules::cell_blocks_kick(cell) ? 1 : 0;
}

u8 session_plchar_classify_kick_cell(bof3::i32 cell) {
    return static_cast<u8>(bof3::PersonalActionRules::classify_kick_cell(cell));
}

bof3::i32 session_plchar_kick_debris_bonus(bof3::u32 roll) {
    return bof3::PersonalActionRules::kick_debris_bonus(roll) ? 1 : 0;
}

u8 session_plchar_kick_berry_outcome(bof3::u32 roll) {
    return static_cast<u8>(bof3::PersonalActionRules::kick_berry_outcome(roll));
}

PlCharPaletteStepResult session_plchar_palette_step(u8 param_value) {
    const auto step = bof3::PersonalActionRules::evaluate_palette_script(param_value);
    return {static_cast<u8>(step.load_palette ? 1 : 0), step.next_param, static_cast<u8>(step.action)};
}

u8 session_plchar_link_poll(u8 option_flags, bof3::i32 anim_done, bof3::i32 slot_free) {
    return static_cast<u8>(bof3::PersonalActionRules::evaluate_link_poll(option_flags, anim_done != 0, slot_free != 0));
}

u8 session_plchar_garr_pause(u8 timer) {
    return static_cast<u8>(bof3::PersonalActionRules::evaluate_garr_pause(timer));
}

u8 session_plchar_release_spawned(bof3::i32 anim_done, u8 counter) {
    return static_cast<u8>(bof3::PersonalActionRules::evaluate_release_spawned(anim_done != 0, counter));
}

PlCharSpawnMeta session_plchar_spawn_meta(bof3::i32 linked) {
    const auto meta = bof3::PersonalActionRules::spawn_params(linked != 0);
    return {meta.z_offset, meta.link};
}
