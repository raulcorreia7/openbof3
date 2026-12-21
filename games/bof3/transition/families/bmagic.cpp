#include "bmagic.h"

#include <bof3/bmagic_rules.hpp>
#include <bof3/combat_formulas.hpp>
#include <bof3/types.hpp>

#include "../session_combat.h"

using bof3::i32;
using bof3::u32;
using bof3::u8;
using bof3::usize;

namespace {
auto breath_actor(BMagicBreathActor spawn) {
    return [spawn](bof3::WhelpBreath::Actor actor, bof3::WhelpBreath::Owner owner) {
        spawn(static_cast<u8>(actor), owner == bof3::WhelpBreath::Owner::Task);
    };
}
} // namespace

void session_bmagic_breath_start(u8 facing, u8* delay, BMagicBreathActor spawn) {
    const auto& breath = session_combat().effects.whelp;
    *delay = breath.aim_delay;
    breath.start(facing, breath_actor(spawn));
}

void session_bmagic_breath_grow(u8* segments, u8* ticks, u8* step, u8* signal) {
    const auto stream = session_combat().effects.whelp.grow({*segments, *ticks, *step, *signal});
    *segments = stream.segments;
    *ticks = stream.ticks;
    *step = stream.step;
    *signal = stream.task_signal;
}

void session_bmagic_breath_wait(u8 signal, u8* mode, BMagicBreathActor spawn) {
    session_combat().effects.whelp.wait_grown(signal, *mode, breath_actor(spawn));
}

u8 session_bmagic_alloc_slot(u8* flags_base, usize stride, usize count, u8 in_use_mask) {
    return bof3::BMagicRules::alloc_free_slot(flags_base, stride, count, in_use_mask);
}

u8 session_bmagic_step_countdown_advance(u8* count, u8* mode, u8 reload_count) {
    return bof3::BMagicRules::step_countdown_advance(*count, *mode, reload_count) ? 1u : 0u;
}

BMagicFadeStepMeta session_bmagic_step_palette_fade(u8 direction, u8* count, u8* mode) {
    const auto step =
        bof3::BMagicRules::step_palette_fade(static_cast<bof3::BMagicPaletteFadeDirection>(direction), *count, *mode);
    return {step.delta, static_cast<u8>(step.finished ? 1u : 0u)};
}

u8 session_bmagic_step_wait_below(u8 live_count, u8 threshold, u8* arg_count, u8* mode) {
    return bof3::BMagicRules::step_wait_below_threshold(live_count, threshold, *arg_count, *mode) ? 1u : 0u;
}

u8 session_bmagic_sparkle_delay(u8 delay_step, u8 index) {
    return bof3::BMagicRules::sparkle_launch_delay(delay_step, index);
}

BMagicRingMeta session_bmagic_ring_spec(u8 spell) {
    const auto spec = bof3::BMagicRules::ring_spec(static_cast<bof3::BMagicRingSpell>(spell));
    return {
        spec.effect_id, spec.band_count,   spec.first_delay,
        spec.stagger,   spec.expand_limit, static_cast<u8>(spec.apply_damage_before_sound ? 1u : 0u),
    };
}

u8 session_bmagic_step_ring_expand(u8* radius_step, u8* shade_level, u8* mode, u8 expand_limit) {
    return bof3::BMagicRules::step_ring_expand(*radius_step, *shade_level, *mode, expand_limit) ? 1u : 0u;
}

u8 session_bmagic_step_ring_end(u8 live_rings, u8* radius_step, u8* shade_level) {
    return bof3::BMagicRules::step_ring_end(live_rings, *radius_step, *shade_level) ? 1u : 0u;
}

BMagicBuffMeta session_bmagic_buff_spec(u8 spell) {
    const auto spec = bof3::BMagicRules::buff_spec(static_cast<bof3::BMagicBuffSpell>(spell));
    return {
        spec.effect_id,
        spec.initial_count,
        spec.child_count,
        spec.root_arg_count,
        static_cast<u8>(spec.copy_palette ? 1u : 0u),
        static_cast<u8>(spec.copy_revive_palettes ? 1u : 0u),
        static_cast<u8>(spec.copy_variant_to_children ? 1u : 0u),
        static_cast<u8>(spec.clear_local_pool ? 1u : 0u),
    };
}

BMagicBuffChildMeta session_bmagic_buff_child(u8 spell, u8 index) {
    const auto child = bof3::BMagicRules::buff_child_init(static_cast<bof3::BMagicBuffSpell>(spell), index);
    return {
        child.param_timer,
        child.arg_count,
        child.pick_vars,
        static_cast<u8>(child.set_pick_vars ? 1u : 0u),
        static_cast<u8>(child.copy_owner_pos ? 1u : 0u),
        static_cast<u8>(child.copy_owner_count_to_timer ? 1u : 0u),
    };
}

BMagicBuffSpikeSpinMeta session_bmagic_step_buff_spike_spin(i32* var0, i32* var1, i32* var2, i32* var5, u8* arg_count,
                                                            u8* timer, u8 param_timer, u8* step) {
    const auto res =
        bof3::BMagicRules::step_buff_spike_spin(*var0, *var1, *var2, *var5, *arg_count, *timer, param_timer, *step);
    return {
        res.glow_mask,
        static_cast<u8>(res.play_sound ? 1u : 0u),
        static_cast<u8>(res.advanced ? 1u : 0u),
    };
}

BMagicBuffSpikeOrbitMeta session_bmagic_step_buff_spike_orbit(i32 var0, i32* var1, u8* arg_count, u8* param_timer,
                                                              u8* timer) {
    const auto res = bof3::BMagicRules::step_buff_spike_orbit(var0, *var1, *arg_count, *param_timer, *timer);
    return {res.angle, res.radius, static_cast<u8>(res.finished ? 1u : 0u)};
}

u8 session_bmagic_spawn_bolts(u8 spell, u8 first, u8 count, u8 (*blocked)(u32), BMagicSpawnBolt spawn) {
    return bof3::BMagicRules::spawn_bolts(static_cast<bof3::BMagicBoltSpell>(spell), first, count, blocked, spawn);
}

u8 session_bmagic_step_countdown_pick_random(u8* arg_count, u8* param_timer, u8* timer, u8* step, u8 random_nibble) {
    return bof3::BMagicRules::step_countdown_pick_random(*arg_count, *param_timer, *timer, *step, random_nibble) ? 1u
                                                                                                                 : 0u;
}

u8 session_bmagic_step_bolt_rise(u8* param_timer, u8* timer, u8* arg_count, u8* step) {
    return bof3::BMagicRules::step_bolt_rise(*param_timer, *timer, *arg_count, *step) ? 1u : 0u;
}

u8 session_bmagic_step_release_target(u8* param_timer, u8* arg_count, u8* step) {
    return bof3::BMagicRules::step_release_target(*param_timer, *arg_count, *step) ? 1u : 0u;
}

u8 session_bmagic_target_battler_id(u8 enemy_side, u8 sub_battler) {
    return bof3::BMagicRules::target_battler_id(enemy_side != 0u, sub_battler);
}

void session_bmagic_spawn_heals(u8 spell, u8 first, u8 count, u8* variant, u8 (*blocked)(u32), BMagicSpawnHeal spawn) {
    bof3::BMagicRules::spawn_heals(static_cast<bof3::BMagicGroupHealSpell>(spell), first, count, *variant, blocked,
                                   spawn);
}

u8 session_bmagic_should_finish_zero_tick(u8 live_count, u8 busy_count) {
    return bof3::BMagicRules::should_finish_on_zero_tick(live_count, busy_count) ? 1u : 0u;
}
