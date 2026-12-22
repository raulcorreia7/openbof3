#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "field_bridge_internal.hpp"
#include "session_field.h"
#include "session_forage.h"
#include "session_ladder.h"
#include "session_party_modes.h"

using bof3::f64;
using bof3::i16;
using bof3::i32;
using bof3::u32;
using bof3::transition::field_bridge::kScale;
using bof3::transition::field_bridge::project_coordinate;

void session_ladder(i32 down, u32 phase) {
    using Ladder = bof3::PartyLadder;
    static constexpr Ladder::Effects effects{
        ladder_advance,     ladder_select, ladder_animate,    ladder_change_area, ladder_shift,     ladder_floor,
        ladder_target,      ladder_grip,   ladder_fade,       ladder_place,       ladder_grab,      ladder_rise_begin,
        ladder_clear_entry, ladder_rise,   ladder_exit_begin, ladder_exit,        ladder_begin,     ladder_approach,
        ladder_turn,        ladder_wait,   ladder_lower,      ladder_touch,       ladder_frame_due, ladder_pose,
        ladder_delay,       ladder_release};
    const auto ladder = session_field_controls().ladder;
    if (down) {
        if (phase <= static_cast<u32>(Ladder::Down::Dismount))
            ladder.descend(ladder.rules, static_cast<Ladder::Down>(phase), effects);
    } else if (phase <= static_cast<u32>(Ladder::Up::Exit)) {
        ladder.ascend(ladder.rules, static_cast<Ladder::Up>(phase), effects);
    }
}

u32 session_forage_action(u32 step, u32 remaining, u32 result) {
    using Forage = bof3::FieldForage;
    const auto phase = step == 1 ? Forage::Phase::Swing : Forage::Phase::Recover;
    switch (session_field_controls().forage.advance({phase, remaining, result})) {
    case Forage::Action::WindUp:
        return FORAGE_WIND_UP;
    case Forage::Action::Probe:
        return FORAGE_PROBE;
    case Forage::Action::Finish:
        return FORAGE_FINISH;
    case Forage::Action::Select:
        return FORAGE_SELECT;
    case Forage::Action::AwaitMessage:
        return FORAGE_WAIT;
    }
    return FORAGE_WAIT;
}

u32 session_forage_coins(u32 roll) {
    return session_field_controls().forage.coins(roll);
}

u32 session_forage_quantity(void) {
    return session_field_controls().forage.quantity;
}

void session_forage_probe(i32 x, i32 y, u32 multiplier, ForageSpawn spawn) {
    bof3::FieldForage::sweep(x / kScale, y / kScale, [=](f64 column, f64 row) {
        return party_forage_cell(static_cast<i16>(static_cast<i32>(column)), static_cast<i16>(static_cast<i32>(row)),
                                 multiplier, spawn) != 0;
    });
}

void session_party_frame(void) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::FrameEffects effects{
        party_frame_gather, party_frame_size,     [](u32 slot) { return party_frame_locked(slot) != 0; },
        party_frame_leader, party_frame_follower,
    };
    const auto frame = session_field_controls().party_modes.frame;
    frame(effects);
}

void session_leader_switch(u32 step) {
    using Modes = bof3::PartyModes;
    if (step > static_cast<u32>(Modes::SwitchStep::End)) return;
    const auto modes = session_field_controls().party_modes;
    const Modes::SwitchEffects effects{
        switch_party_size,
        switch_leader_facing,
        [] { return switch_leader_x() / kScale; },
        [] { return switch_leader_y() / kScale; },
        switch_leader_height,
        [] { return switch_leader_on_map() != 0; },
        switch_saved_flags,
        switch_select_member,
        [](bool reset_state) { switch_select_leader(reset_state ? 1 : 0); },
        switch_member_mode,
        switch_member_width,
        switch_member_facing,
        switch_member_tint,
        [](f64 x, f64 y) { return switch_read_height(project_coordinate(x, 0), project_coordinate(y, 0)); },
        [](f64 x, f64 y, u32 width, i32 height) {
            return switch_probe_spot(project_coordinate(x, 0), project_coordinate(y, 0), width, height) != 0;
        },
        [](f64 x, f64 y) { switch_stage_xy(project_coordinate(x, 0), project_coordinate(y, 0)); },
        switch_stage_height,
        [] { return switch_staged_x() / kScale; },
        [] { return switch_staged_y() / kScale; },
        switch_save_and_clear_timer,
        switch_restore_timer,
        switch_mark_switching,
        switch_advance_step,
        switch_set_step,
        switch_spin_leader,
        switch_leader_timer,
        switch_set_member_tint,
        switch_finish_member,
        switch_swap_members,
        switch_load_member,
        switch_set_follower_facing,
        [](u32 slot, f64 x, f64 y) { switch_set_member_xy(slot, project_coordinate(x, 0), project_coordinate(y, 0)); },
        switch_set_member_height,
        switch_select_script,
        [] {
            const auto cam = switch_camera();
            return Modes::Camera{cam.x / kScale, cam.y / kScale, cam.height};
        },
        [](u32 speed, f64 target_x, f64 target_y, i32 rise, u32 steps) {
            // Retail stores the scroll divisor in a single unsigned byte and the rise in s16.
            const auto& policy = session_field_controls().party_modes;
            const i32 delta = policy.camera_height_delta(static_cast<i16>(rise), steps & 0xffu);
            switch_apply_camera(speed, project_coordinate(target_x, 0), project_coordinate(target_y, 0), delta);
        },
        switch_set_leader_timer,
        [] { return switch_camera_moving() != 0; },
        switch_finish,
    };
    modes.leader_switch(modes, static_cast<Modes::SwitchStep>(step), effects);
}

void session_menu_run(u32 step) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::MenuEffects effects{
        menu_request,
        [] { return menu_open() != 0; },
        menu_close,
    };
    const auto menu = session_field_controls().party_modes.menu_run;
    menu(step, effects);
}

void session_battle_gather(u32 step) {
    using Modes = bof3::PartyModes;
    static constexpr Modes::BattleGatherEffects effects{
        [] { return battle_gather_is_random() != 0; },
        battle_gather_roll_preemptive,
        [](bool waiting) { return battle_gather_party_size(waiting ? 1 : 0); },
        battle_gather_prepare_follower,
        battle_gather_clear_indicator,
        battle_gather_set_wait_step,
        [] { return battle_gather_indicator_pending() != 0; },
        [] { return battle_gather_indicator_done() != 0; },
        [](u32 slot) { return battle_gather_follower_ready(slot) != 0; },
        battle_gather_start_battle,
    };
    const auto gather = session_field_controls().party_modes.battle_gather;
    gather(step, effects);
}

void session_personal_action(const PersonalContext* context) {
    using Modes = bof3::PartyModes;
    if (!context) return;
    const auto modes = session_field_controls().party_modes;
    const Modes::PersonalState state{
        context->follower != 0,     context->cancel_input != 0, context->leader_busy != 0, context->request_active != 0,
        context->walk_locked != 0,  context->x / kScale,        context->y / kScale,       context->target_x / kScale,
        context->target_y / kScale, context->target_wide != 0,
    };
    const Modes::PersonalEffects effects{
        personal_clear_mode,
        personal_run_handler,
        [] { return personal_mode_cleared() != 0; },
        context->follower ? static_cast<void (*)()>([] { personal_finish(1); })
                          : static_cast<void (*)()>([] { personal_finish(0); }),
    };
    modes.personal_action(modes, state, effects);
}

i32 session_follower_resume(i32 active) {
    return session_field_controls().party_modes.follower_resume(active != 0) ? 1 : 0;
}
