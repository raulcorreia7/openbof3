#include <bof3/bmagic_rules.hpp>
#include <bof3/types.hpp>

namespace bof3 {

namespace {

usize find_free_slot(const u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    if (flags_base == nullptr || stride == 0u) {
        return BMagicRules::kNoSlotWide;
    }
    for (usize index = 0u; index < count; ++index) {
        if ((flags_base[index * stride] & in_use_mask) == 0u) {
            return index;
        }
    }
    return BMagicRules::kNoSlotWide;
}

void mark_slot(u8* flags_base, usize stride, usize index, u8 in_use_mask) noexcept {
    auto& flags = flags_base[index * stride];
    flags = static_cast<u8>(flags | in_use_mask);
}

} // namespace

u8 BMagicRules::alloc_free_slot(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = find_free_slot(flags_base, stride, count, in_use_mask);
    if (index >= static_cast<usize>(kNoSlot)) {
        return kNoSlot;
    }
    mark_slot(flags_base, stride, index, in_use_mask);
    return static_cast<u8>(index);
}

usize BMagicRules::alloc_free_slot_wide(u8* flags_base, usize stride, usize count, u8 in_use_mask) noexcept {
    const auto index = find_free_slot(flags_base, stride, count, in_use_mask);
    if (index == kNoSlotWide) {
        return kNoSlotWide;
    }
    mark_slot(flags_base, stride, index, in_use_mask);
    return index;
}

bool BMagicRules::step_countdown_advance(u8& count, u8& mode, u8 reload_count) noexcept {
    count = static_cast<u8>(count - 1u);
    if (count != 0u) {
        return false;
    }
    count = reload_count;
    mode = static_cast<u8>(mode + 1u);
    return true;
}

BMagicPaletteFadeStep BMagicRules::step_palette_fade(BMagicPaletteFadeDirection direction, u8& count,
                                                     u8& mode) noexcept {
    BMagicPaletteFadeStep result{};
    result.delta = (direction == BMagicPaletteFadeDirection::Brighten) ? i8{1} : i8{-1};
    count = static_cast<u8>(count - 1u);
    if (count == 0u) {
        mode = static_cast<u8>(mode + 1u);
        result.finished = true;
    }
    return result;
}

bool BMagicRules::step_wait_below_threshold(u8 live_count, u8 threshold, u8& arg_count, u8& mode) noexcept {
    if (live_count >= threshold) {
        return false;
    }
    arg_count = kPaletteFadeFrames;
    mode = static_cast<u8>(mode + 1u);
    return true;
}

u8 BMagicRules::sparkle_launch_delay(u8 delay_step, u8 index) noexcept {
    return static_cast<u8>((delay_step * static_cast<u8>(index >> 2u)) + 1u);
}

BMagicRingSpec BMagicRules::ring_spec(BMagicRingSpell spell) noexcept {
    switch (spell) {
    case BMagicRingSpell::Ebonfire:
        return {.effect_id = 52u,
                .band_count = 6u,
                .first_delay = 1u,
                .stagger = 6u,
                .expand_limit = 16u,
                .apply_damage_before_sound = false};
    case BMagicRingSpell::Flare:
        return {.effect_id = 22u,
                .band_count = 6u,
                .first_delay = 1u,
                .stagger = 6u,
                .expand_limit = 16u,
                .apply_damage_before_sound = true};
    }
    return {};
}

bool BMagicRules::step_ring_expand(u8& radius_step, u8& shade_level, u8& mode, u8 expand_limit) noexcept {
    radius_step = static_cast<u8>(radius_step + 1u);
    shade_level = static_cast<u8>(shade_level + 1u);
    if (radius_step == expand_limit) {
        mode = static_cast<u8>(mode + 1u);
        return true;
    }
    return false;
}

bool BMagicRules::step_ring_end(u8 live_rings, u8& radius_step, u8& shade_level) noexcept {
    if (live_rings < 4u && radius_step != 0u) {
        radius_step = static_cast<u8>(radius_step - 1u);
    }
    if (live_rings < 3u && shade_level != 0u) {
        shade_level = static_cast<u8>(shade_level - 1u);
    }
    return shade_level == 0u && live_rings == 0u;
}

BMagicBuffSpec BMagicRules::buff_spec(BMagicBuffSpell spell) noexcept {
    switch (spell) {
    case BMagicBuffSpell::Celerity:
        return {.effect_id = 74u,
                .initial_count = 16u,
                .child_count = 4u,
                .root_arg_count = 0u,
                .copy_palette = true,
                .copy_revive_palettes = false,
                .copy_variant_to_children = false,
                .clear_local_pool = false};
    case BMagicBuffSpell::Steroids:
        return {.effect_id = 5u,
                .initial_count = 16u,
                .child_count = 4u,
                .root_arg_count = 0u,
                .copy_palette = true,
                .copy_revive_palettes = false,
                .copy_variant_to_children = true,
                .clear_local_pool = false};
    case BMagicBuffSpell::LastResort:
        return {.effect_id = 0x47u,
                .initial_count = 16u,
                .child_count = 8u,
                .root_arg_count = 0u,
                .copy_palette = false,
                .copy_revive_palettes = false,
                .copy_variant_to_children = false,
                .clear_local_pool = false};
    case BMagicBuffSpell::Revive:
        return {.effect_id = 98u,
                .initial_count = 60u,
                .child_count = 0u,
                .root_arg_count = 1u,
                .copy_palette = false,
                .copy_revive_palettes = true,
                .copy_variant_to_children = false,
                .clear_local_pool = true};
    }
    return {};
}

BMagicBuffChildInit BMagicRules::buff_child_init(BMagicBuffSpell spell, u8 index) noexcept {
    switch (spell) {
    case BMagicBuffSpell::Celerity:
        return {.param_timer = static_cast<u8>(index * 8u),
                .arg_count = static_cast<u8>((index * 8u) + 1u),
                .pick_vars = index,
                .set_pick_vars = true,
                .copy_owner_pos = false,
                .copy_owner_count_to_timer = true};
    case BMagicBuffSpell::Steroids:
        return {.param_timer = static_cast<u8>(index * 8u),
                .arg_count = static_cast<u8>((index * 8u) + 1u),
                .pick_vars = 0u,
                .set_pick_vars = false,
                .copy_owner_pos = false,
                .copy_owner_count_to_timer = true};
    case BMagicBuffSpell::LastResort:
        return {.param_timer = static_cast<u8>((index & 3u) * 8u),
                .arg_count = static_cast<u8>(((index >> 2u) * 40u) + 17u),
                .pick_vars = 0u,
                .set_pick_vars = false,
                .copy_owner_pos = true,
                .copy_owner_count_to_timer = false};
    case BMagicBuffSpell::Revive:
        return {};
    }
    return {};
}

BMagicBuffSpikeSpinStep BMagicRules::step_buff_spike_spin(i32& var0, i32& var1, i32& var2, i32& var5, u8& arg_count,
                                                          u8& timer, u8 param_timer, u8& step) noexcept {
    BMagicBuffSpikeSpinStep result{};
    result.glow_mask = (var0 == 4 && timer < 5u) ? 0x40u : 0x18u;
    if (var0 < 4) {
        var1 += 1;
        if ((var1 & 7) == 0) {
            var0 += 1;
        }
    }
    arg_count = static_cast<u8>(arg_count + static_cast<u8>(var0));
    if (var0 == 4) {
        timer = static_cast<u8>(timer - 1u);
        if (timer == 0u) {
            result.play_sound = (param_timer == 0u);
            var1 = 8;
            var2 = 8;
            var5 = 8;
            step = static_cast<u8>(step + 1u);
            result.advanced = true;
        }
    }
    return result;
}

BMagicBuffSpikeOrbitStep BMagicRules::step_buff_spike_orbit(i32 var0, i32& var1, u8& arg_count, u8& param_timer,
                                                            u8& timer) noexcept {
    var1 += 4;
    arg_count = static_cast<u8>(arg_count + static_cast<u8>(var0));
    param_timer = static_cast<u8>(param_timer + 2u);
    const auto phase = static_cast<u16>(param_timer & 0x1Fu);
    const auto angle = static_cast<i16>(phase << 7u);
    const i32 radius = (static_cast<i32>(timer) * var1) + 0xB0;
    timer = static_cast<u8>(timer + 1u);
    return {.angle = angle, .radius = radius, .finished = (timer == 0x10u)};
}

u8 BMagicRules::bolt_child_effect_id(BMagicBoltSpell spell) noexcept {
    switch (spell) {
    case BMagicBoltSpell::Jolt:
        return 20u;
    case BMagicBoltSpell::Lightning:
        return 14u;
    }
    return 0u;
}

bool BMagicRules::step_countdown_pick_random(u8& arg_count, u8& param_timer, u8& timer, u8& step,
                                             u8 random_nibble) noexcept {
    arg_count = static_cast<u8>(arg_count - 1u);
    if (arg_count != 0u) {
        return false;
    }
    param_timer = static_cast<u8>(random_nibble & 0x0Fu);
    arg_count = 0u;
    timer = 0u;
    step = static_cast<u8>(step + 1u);
    return true;
}

bool BMagicRules::step_bolt_rise(u8& param_timer, u8& timer, u8& arg_count, u8& step) noexcept {
    param_timer = static_cast<u8>(param_timer + 1u);
    timer = static_cast<u8>(timer + 4u);
    if (timer != 16u) {
        return false;
    }
    arg_count = 8u;
    step = static_cast<u8>(step + 1u);
    return true;
}

bool BMagicRules::step_release_target(u8& param_timer, u8& arg_count, u8& step) noexcept {
    param_timer = static_cast<u8>(param_timer + 1u);
    arg_count = static_cast<u8>(arg_count - 1u);
    if (arg_count != 0u) {
        return false;
    }
    step = static_cast<u8>(step + 1u);
    return true;
}

u8 BMagicRules::target_battler_id(bool enemy_side, u8 sub_battler) noexcept {
    return enemy_side ? static_cast<u8>(sub_battler + 3u) : sub_battler;
}

BMagicGroupHealSpec BMagicRules::group_heal_spec(BMagicGroupHealSpell spell) noexcept {
    switch (spell) {
    case BMagicGroupHealSpell::Vitalize:
        return {.fade_handler_id = 0x26u, .task_variant = 0u, .stagger_frames = 28u};
    case BMagicGroupHealSpell::Vigor:
        return {.fade_handler_id = 0x24u, .task_variant = 1u, .stagger_frames = 28u};
    }
    return {};
}

bool BMagicRules::should_finish_on_zero_tick(u8 live_count, u8 busy_count) noexcept {
    return live_count == 0u && busy_count == 0u;
}

} // namespace bof3
