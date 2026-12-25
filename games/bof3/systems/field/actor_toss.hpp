#pragma once

#include <bof3/assets/schema/types.hpp>

#include <vector>

namespace bof3::actor_effects {

namespace detail::toss {
inline constexpr i32 kArcHighRise = 0x300000;
inline constexpr i32 kArcMidRise = 0x200000;
inline constexpr i32 kArcLowRise = 0x100000;
inline constexpr i32 kArcGravity = 0x80000;
inline constexpr i32 kDefaultFallClearance = 0x80;
inline constexpr u32 kFixedShift = 16u;
inline constexpr u32 kFacingMask = 7u;
inline constexpr u32 kTossSceneId = 0x18u;
inline constexpr u32 kTossScriptId = 8u;
inline constexpr u32 kTossRouteKind = 3u;
inline constexpr u8 kStageClearSelf = 3u;
} // namespace detail::toss

struct Arc {
    i32 rise;    // 16.16 vertical speed
    i32 gravity; // 16.16 gravity subtracted each step
};

struct Rules {
    std::vector<Arc> arcs{
        {detail::toss::kArcHighRise, detail::toss::kArcGravity},
        {detail::toss::kArcMidRise, detail::toss::kArcGravity},
        {detail::toss::kArcLowRise, detail::toss::kArcGravity},
    };
    i32 fall_clearance{detail::toss::kDefaultFallClearance};
};

[[nodiscard]] constexpr i16 WholeCell(i32 fixed) noexcept {
    return static_cast<i16>(static_cast<u32>(fixed) >> detail::toss::kFixedShift);
}

[[nodiscard]] constexpr i32 WrapAdd(i32 left, i32 right) noexcept {
    return static_cast<i32>(static_cast<u32>(left) + static_cast<u32>(right));
}

[[nodiscard]] constexpr i32 WrapSub(i32 left, i32 right) noexcept {
    return static_cast<i32>(static_cast<u32>(left) - static_cast<u32>(right));
}

[[nodiscard]] constexpr u16 WrapAdd16(u16 left, u16 right) noexcept {
    return static_cast<u16>(static_cast<u32>(left) + static_cast<u32>(right));
}

enum class TossStage : u8 { None, Start, Launch, Fall, ClearSelf };

[[nodiscard]] constexpr TossStage TossStageFor(u8 mode) noexcept {
    switch (mode) {
    case 0:
        return TossStage::Start;
    case 1:
        return TossStage::Launch;
    case 2:
        return TossStage::Fall;
    case detail::toss::kStageClearSelf:
        return TossStage::ClearSelf;
    default:
        return TossStage::None;
    }
}

struct TossStartState {
    u32 leader_facing;
};

struct Position {
    i32 x, y, z;
};

struct TossStartEffects {
    void (*set_direction)(u32);
    void (*select_scene)(u32);
    void (*set_scale_flag)(u32);
    void (*set_active_flags)(u32);
    void (*set_mirror)(u32);
    void (*select_script)(u32);
    Position (*source_position)();
    void (*set_position_x)(i32);
    void (*set_position_y)(i32);
    void (*set_tint_flags)(u32);
    void (*set_position_z)(i32);
    void (*set_tint_rgb)(u32, u32, u32);
    void (*move_route)(u32, u32, u32);
    void (*launch)();

    void SetDirection(u32 direction) const { set_direction(direction); }
    void SelectScene(u32 scene) const { select_scene(scene); }
    void SetScaleFlag(u32 flag) const { set_scale_flag(flag); }
    void SetActiveFlags(u32 flags) const { set_active_flags(flags); }
    void SetMirror(u32 mirror) const { set_mirror(mirror); }
    void SelectScript(u32 script) const { select_script(script); }
    [[nodiscard]] Position SourcePosition() const { return source_position(); }
    void SetPositionX(i32 x) const { set_position_x(x); }
    void SetPositionY(i32 y) const { set_position_y(y); }
    void SetTintFlags(u32 flags) const { set_tint_flags(flags); }
    void SetPositionZ(i32 z) const { set_position_z(z); }
    void SetTintRgb(u32 r, u32 g, u32 b) const { set_tint_rgb(r, g, b); }
    void MoveRoute(u32 a, u32 b, u32 c) const { move_route(a, b, c); }
    void Launch() const { launch(); }
};

struct TossLaunchState {
    i32 x{}, y{}, z{};
    i32 vx{}, vy{}, vz{};
    i32 gravity{};
    i16 floor{};
    u8 mode{};
    u8 step{};
    bool offscreen{};
};

struct TossLaunchEffects {
    void (*load_arc)(i32 vz, i32 gravity, u8 mode);
    void (*set_position)(i32 x, i32 y, i32 z);
    void (*set_vertical_speed)(i32 vz);
    void (*anim_loop)();
    void (*set_draw_mode)();

    void LoadArc(i32 vz, i32 gravity, u8 mode) const { load_arc(vz, gravity, mode); }
    void SetPosition(i32 x, i32 y, i32 z) const { set_position(x, y, z); }
    void SetVerticalSpeed(i32 vz) const { set_vertical_speed(vz); }
    void AnimLoop() const { anim_loop(); }
    void SetDrawMode() const { set_draw_mode(); }
};

struct TossFallState {
    i16 counter{};
    i16 floor{};
    u8 mode{};
    bool offscreen{};
};

struct Motion {
    i32 z, vz, gravity;
};

struct TossFallEffects {
    void (*set_mode)(u8);
    void (*play_sound)();
    Motion (*get_motion)();
    void (*set_position_z)(i32);
    void (*set_vertical_speed)(i32);
    void (*anim_loop)();
    void (*set_draw_mode)();

    void SetMode(u8 mode) const { set_mode(mode); }
    void PlaySound() const { play_sound(); }
    [[nodiscard]] Motion GetMotion() const { return get_motion(); }
    void SetPositionZ(i32 z) const { set_position_z(z); }
    void SetVerticalSpeed(i32 vz) const { set_vertical_speed(vz); }
    void AnimLoop() const { anim_loop(); }
    void SetDrawMode() const { set_draw_mode(); }
};

template <class Callbacks> inline void ApplyTossStart(TossStartState state, const Callbacks& effects) {
    const u32 direction = state.leader_facing & detail::toss::kFacingMask;
    effects.SetDirection(direction);
    effects.SelectScene(detail::toss::kTossSceneId);
    effects.SetScaleFlag(0);
    effects.SetActiveFlags(0);
    effects.SetMirror(0);
    effects.SelectScript(detail::toss::kTossScriptId);
    const Position source = effects.SourcePosition();
    effects.SetPositionX(source.x);
    effects.SetPositionY(source.y);
    effects.SetTintFlags(0);
    effects.SetPositionZ(source.z);
    effects.SetTintRgb(0, 0, 0);
    effects.MoveRoute(detail::toss::kTossRouteKind, 0, direction);
    effects.Launch();
}

template <class Callbacks>
inline void ApplyTossLaunch(const Rules& table, const TossLaunchState& state, const Callbacks& effects) {
    i32 vz = state.vz;
    i32 gravity = state.gravity;
    if (state.floor >= WholeCell(state.z) || state.offscreen || state.mode == 0) {
        const Arc arc = state.step < table.arcs.size() ? table.arcs[state.step] : Arc{};
        effects.LoadArc(arc.rise, arc.gravity, static_cast<u8>(state.mode + 1u));
        vz = arc.rise;
        gravity = arc.gravity;
    }
    effects.SetPosition(WrapAdd(state.x, state.vx), WrapAdd(state.y, state.vy), WrapAdd(state.z, vz));
    effects.SetVerticalSpeed(WrapSub(vz, gravity));
    effects.AnimLoop();
    effects.SetDrawMode();
}

template <class Callbacks>
inline void ApplyTossFall(const Rules& table, TossFallState state, const Callbacks& effects) {
    const i32 counter = state.counter;
    const i32 floor = state.floor;
    if (counter >= floor + table.fall_clearance || counter < floor || state.offscreen) {
        effects.SetMode(static_cast<u8>(state.mode + 1u));
        effects.PlaySound();
    }
    const Motion motion = effects.GetMotion();
    effects.SetPositionZ(WrapAdd(motion.z, motion.vz));
    effects.SetVerticalSpeed(WrapSub(motion.vz, motion.gravity));
    effects.AnimLoop();
    effects.SetDrawMode();
}

} // namespace bof3::actor_effects
