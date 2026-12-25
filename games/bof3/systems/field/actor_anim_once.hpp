#pragma once

#include <bof3/systems/field/actor_toss.hpp>
#include <bof3/assets/schema/types.hpp>

namespace bof3::actor_effects {

inline constexpr u8 kActorInUseFlag = 0x01u;

namespace detail::anim_once {
inline constexpr u32 kByteMask = 0xFFu;
inline constexpr u32 kMirrorBitShift = 7u;
inline constexpr u32 kScriptIdMask = 0x7Fu;
} // namespace detail::anim_once

enum class AnimOnceStage : u8 { None, Start, Play, ClearSelf };

[[nodiscard]] constexpr AnimOnceStage AnimOnceStageFor(u8 mode) noexcept {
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

[[nodiscard]] constexpr LinkedOffset ApplyLinkedOffset(const LinkedOffsetState& state) noexcept {
    LinkedOffset result{};
    if (state.index >= state.slot_count) return result;

    if (!state.hidden) {
        result.write = true;
        result.screen_x = WrapAdd16(state.target_screen_x, state.screen_x);
        result.screen_y =
            static_cast<i16>(WrapAdd16(static_cast<u16>(state.target_screen_y), static_cast<u16>(state.screen_y)));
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

    void SelectScene(u32 scene) const { select_scene(scene); }
    void SetScaleFlag(u32 flag) const { set_scale_flag(flag); }
    void SetActiveFlags(u32 flags) const { set_active_flags(flags); }
    [[nodiscard]] u32 ActionByte() const { return action_byte(); }
    void SetMirror(u32 mirror) const { set_mirror(mirror); }
    void SelectScript(u32 script) const { select_script(script); }
    void SetMode(u32 mode) const { set_mode(mode); }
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

    [[nodiscard]] u32 StepOnce() const { return step_once(); }
    [[nodiscard]] u32 Timer() const { return timer(); }
    void SetTimer(u32 value) const { set_timer(value); }
    void SetMode(u32 mode) const { set_mode(mode); }
    [[nodiscard]] AnimOncePlayStatus Status() const { return status(); }
    void AddGridActor() const { add_grid_actor(); }
};

template <class Callbacks> inline void ApplyAnimOnceStart(AnimOnceStartState state, const Callbacks& effects) {
    effects.SelectScene(state.script_section);
    effects.SetScaleFlag(1);
    effects.SetActiveFlags(0);
    const u32 packed = effects.ActionByte() & detail::anim_once::kByteMask;
    effects.SetMirror(packed >> detail::anim_once::kMirrorBitShift);
    effects.SelectScript(packed & detail::anim_once::kScriptIdMask);
    effects.SetMode(1);
}

template <class Callbacks> inline void ApplyAnimOncePlay(const Callbacks& effects) {
    if ((effects.StepOnce() & detail::anim_once::kByteMask) != 0u) {
        const u32 remaining = (effects.Timer() - 1u) & detail::anim_once::kByteMask;
        effects.SetTimer(remaining);
        if (remaining == 0u) effects.SetMode(2);
    }
    const AnimOncePlayStatus status = effects.Status();
    if (status.option_flags != 0u && status.option_flags == status.script_pc_low) effects.SetMode(2);
    effects.AddGridActor();
}

} // namespace bof3::actor_effects
