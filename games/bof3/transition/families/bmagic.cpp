#include "bmagic.h"

#include <bof3/bmagic_rules.hpp>

uint8_t session_bmagic_alloc_slot(uint8_t* flags_base, size_t stride, size_t count, uint8_t in_use_mask) {
    return bof3::BMagicRules::alloc_free_slot(flags_base, stride, count, in_use_mask);
}

uint8_t session_bmagic_step_countdown_advance(uint8_t* count, uint8_t* mode, uint8_t reload_count) {
    return bof3::BMagicRules::step_countdown_advance(*count, *mode, reload_count) ? 1u : 0u;
}

BMagicFadeStepMeta session_bmagic_step_palette_fade(uint8_t direction, uint8_t* count, uint8_t* mode) {
    const auto step =
        bof3::BMagicRules::step_palette_fade(static_cast<bof3::BMagicPaletteFadeDirection>(direction), *count, *mode);
    return {step.delta, static_cast<uint8_t>(step.finished ? 1u : 0u)};
}

uint8_t session_bmagic_step_wait_below(uint8_t live_count, uint8_t threshold, uint8_t* arg_count, uint8_t* mode) {
    return bof3::BMagicRules::step_wait_below_threshold(live_count, threshold, *arg_count, *mode) ? 1u : 0u;
}

uint8_t session_bmagic_sparkle_delay(uint8_t delay_step, uint8_t index) {
    return bof3::BMagicRules::sparkle_launch_delay(delay_step, index);
}

BMagicRingMeta session_bmagic_ring_spec(uint8_t spell) {
    const auto spec = bof3::BMagicRules::ring_spec(static_cast<bof3::BMagicRingSpell>(spell));
    return {
        spec.effect_id, spec.band_count,   spec.first_delay,
        spec.stagger,   spec.expand_limit, static_cast<uint8_t>(spec.apply_damage_before_sound ? 1u : 0u),
    };
}

uint8_t session_bmagic_step_ring_expand(uint8_t* radius_step, uint8_t* shade_level, uint8_t* mode,
                                        uint8_t expand_limit) {
    return bof3::BMagicRules::step_ring_expand(*radius_step, *shade_level, *mode, expand_limit) ? 1u : 0u;
}

uint8_t session_bmagic_step_ring_end(uint8_t live_rings, uint8_t* radius_step, uint8_t* shade_level) {
    return bof3::BMagicRules::step_ring_end(live_rings, *radius_step, *shade_level) ? 1u : 0u;
}

BMagicBuffMeta session_bmagic_buff_spec(uint8_t spell) {
    const auto spec = bof3::BMagicRules::buff_spec(static_cast<bof3::BMagicBuffSpell>(spell));
    return {
        spec.effect_id,
        spec.initial_count,
        spec.child_count,
        spec.root_arg_count,
        static_cast<uint8_t>(spec.copy_palette ? 1u : 0u),
        static_cast<uint8_t>(spec.copy_revive_palettes ? 1u : 0u),
        static_cast<uint8_t>(spec.copy_variant_to_children ? 1u : 0u),
        static_cast<uint8_t>(spec.clear_local_pool ? 1u : 0u),
    };
}

BMagicBuffChildMeta session_bmagic_buff_child(uint8_t spell, uint8_t index) {
    const auto child = bof3::BMagicRules::buff_child_init(static_cast<bof3::BMagicBuffSpell>(spell), index);
    return {
        child.param_timer,
        child.arg_count,
        child.pick_vars,
        static_cast<uint8_t>(child.set_pick_vars ? 1u : 0u),
        static_cast<uint8_t>(child.copy_owner_pos ? 1u : 0u),
        static_cast<uint8_t>(child.copy_owner_count_to_timer ? 1u : 0u),
    };
}

BMagicBuffSpikeSpinMeta session_bmagic_step_buff_spike_spin(int32_t* var0, int32_t* var1, int32_t* var2, int32_t* var5,
                                                            uint8_t* arg_count, uint8_t* timer, uint8_t param_timer,
                                                            uint8_t* step) {
    const auto res =
        bof3::BMagicRules::step_buff_spike_spin(*var0, *var1, *var2, *var5, *arg_count, *timer, param_timer, *step);
    return {
        res.glow_mask,
        static_cast<uint8_t>(res.play_sound ? 1u : 0u),
        static_cast<uint8_t>(res.advanced ? 1u : 0u),
    };
}

BMagicBuffSpikeOrbitMeta session_bmagic_step_buff_spike_orbit(int32_t var0, int32_t* var1, uint8_t* arg_count,
                                                              uint8_t* param_timer, uint8_t* timer) {
    const auto res = bof3::BMagicRules::step_buff_spike_orbit(var0, *var1, *arg_count, *param_timer, *timer);
    return {res.angle, res.radius, static_cast<uint8_t>(res.finished ? 1u : 0u)};
}

uint8_t session_bmagic_bolt_child_effect_id(uint8_t spell) {
    return bof3::BMagicRules::bolt_child_effect_id(static_cast<bof3::BMagicBoltSpell>(spell));
}

uint8_t session_bmagic_step_countdown_pick_random(uint8_t* arg_count, uint8_t* param_timer, uint8_t* timer,
                                                  uint8_t* step, uint8_t random_nibble) {
    return bof3::BMagicRules::step_countdown_pick_random(*arg_count, *param_timer, *timer, *step, random_nibble) ? 1u
                                                                                                                 : 0u;
}

uint8_t session_bmagic_step_bolt_rise(uint8_t* param_timer, uint8_t* timer, uint8_t* arg_count, uint8_t* step) {
    return bof3::BMagicRules::step_bolt_rise(*param_timer, *timer, *arg_count, *step) ? 1u : 0u;
}

uint8_t session_bmagic_step_release_target(uint8_t* param_timer, uint8_t* arg_count, uint8_t* step) {
    return bof3::BMagicRules::step_release_target(*param_timer, *arg_count, *step) ? 1u : 0u;
}

uint8_t session_bmagic_target_battler_id(uint8_t enemy_side, uint8_t sub_battler) {
    return bof3::BMagicRules::target_battler_id(enemy_side != 0u, sub_battler);
}

BMagicGroupHealMeta session_bmagic_group_heal_spec(uint8_t spell) {
    const auto spec = bof3::BMagicRules::group_heal_spec(static_cast<bof3::BMagicGroupHealSpell>(spell));
    return {spec.fade_handler_id, spec.task_variant, spec.stagger_frames};
}

uint8_t session_bmagic_should_finish_zero_tick(uint8_t live_count, uint8_t busy_count) {
    return bof3::BMagicRules::should_finish_on_zero_tick(live_count, busy_count) ? 1u : 0u;
}
