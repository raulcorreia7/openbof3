#pragma once

#include <bof3/assets/schema/types.hpp>

#include <cstdint>

namespace bof3 {

// Actor motion integration and reset. Every input and output is explicit so a
// world can replace either decision without touching the actor record layout.
struct ActorMotion {
    struct Point {
        i32 x{}, y{};

        bool operator==(const Point&) const = default;
    };

    struct SelfState {
        u8 var0{}, var1{}, active_flags{}, counter{}, timer{};
        i32 scale_x{}, scale_y{}, angle_x{}, angle_y{}, angle_z{};

        bool operator==(const SelfState&) const = default;
    };

    struct CurrentState {
        u8 interaction_flags{}, timer_75{}, script_count{}, target_direction{}, callback_index{}, move_timer{};
        u16 script_cursor{}, roll_90{};

        bool operator==(const CurrentState&) const = default;
    };

    struct ResetState {
        SelfState self{};
        CurrentState current{};

        bool operator==(const ResetState&) const = default;
    };

    static constexpr i32 kFullScaleFixed = 0x10000;
    static constexpr u8 kNoCallbackIndex = 0xFFu;

    static Point DefaultApplyVelocity(Point position, i32 velocity_x, i32 velocity_y) noexcept;
    static ResetState DefaultReset(ResetState) noexcept;

    Point (*apply_velocity)(Point, i32 velocity_x, i32 velocity_y) noexcept = &DefaultApplyVelocity;
    ResetState (*reset)(ResetState) noexcept = &DefaultReset;

    [[nodiscard]] bool Valid() const noexcept { return apply_velocity && reset; }
};

} // namespace bof3
