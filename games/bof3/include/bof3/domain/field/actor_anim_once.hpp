#pragma once

#include <bof3/domain/field/actor_toss.hpp>
#include <bof3/types.hpp>

namespace bof3::actor_effects {

inline constexpr u8 kActorInUseFlag = 0x01u;

enum class AnimOnceStage : u8 { None, Start, Play, ClearSelf };

[[nodiscard]] constexpr AnimOnceStage anim_once_stage_for(u8 mode) noexcept {
    switch (mode) {
    case 0:
        return AnimOnceStage::Start;
    case 1:
        return AnimOnceStage::Play;
    case 2:
        return AnimOnceStage::ClearSelf;
    default:
        return AnimOnceStage::None;
    }
}

struct LinkedOffsetState {
    u8 index{};
    u32 slot_count{};
    bool hidden{};
    u16 screen_x{};
    i16 screen_y{};
    u8 draw_layer{};
    u16 target_screen_x{};
    i16 target_screen_y{};
    u8 target_draw_layer{};
    u8 target_flags{};
};

struct LinkedOffset {
    bool write{};
    u16 screen_x{};
    i16 screen_y{};
    u8 draw_layer{};
    bool clear_self{};
};

[[nodiscard]] constexpr LinkedOffset apply_linked_offset(const LinkedOffsetState& state) noexcept {
    LinkedOffset result{};
    if (state.index >= state.slot_count) return result;

    if (!state.hidden) {
        result.write = true;
        result.screen_x = wrap_add16(state.target_screen_x, state.screen_x);
        result.screen_y =
            static_cast<i16>(wrap_add16(static_cast<u16>(state.target_screen_y), static_cast<u16>(state.screen_y)));
        result.draw_layer = state.draw_layer;
    }
    result.clear_self = (state.target_flags & kActorInUseFlag) == 0u;
    return result;
}

struct AnimOnceStartState {
    u32 script_section;
};

struct AnimOnceStartEffects {
    void (*select_scene)(u32);
    void (*set_scale_flag)(u32);
    void (*set_active_flags)(u32);
    u32 (*action_byte)();
    void (*set_mirror)(u32);
    void (*select_script)(u32);
    void (*set_mode)(u32);
};

struct AnimOncePlayStatus {
    u8 option_flags;
    u8 script_pc_low;
};

struct AnimOncePlayEffects {
    u32 (*step_once)();
    u32 (*timer)();
    void (*set_timer)(u32);
    void (*set_mode)(u32);
    AnimOncePlayStatus (*status)();
    void (*add_grid_actor)();
};

template <class Callbacks> inline void apply_anim_once_start(AnimOnceStartState state, const Callbacks& effects) {
    effects.select_scene(state.script_section);
    effects.set_scale_flag(1);
    effects.set_active_flags(0);
    const u32 packed = effects.action_byte() & 0xFFu;
    effects.set_mirror(packed >> 7);
    effects.select_script(packed & 0x7Fu);
    effects.set_mode(1);
}

template <class Callbacks> inline void apply_anim_once_play(const Callbacks& effects) {
    if ((effects.step_once() & 0xFFu) != 0u) {
        const u32 remaining = (effects.timer() - 1u) & 0xFFu;
        effects.set_timer(remaining);
        if (remaining == 0u) effects.set_mode(2);
    }
    const AnimOncePlayStatus status = effects.status();
    if (status.option_flags != 0u && status.option_flags == status.script_pc_low) effects.set_mode(2);
    effects.add_grid_actor();
}

} // namespace bof3::actor_effects
