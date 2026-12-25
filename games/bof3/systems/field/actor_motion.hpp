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

    // Actor_ApplyVelocity: positive planar velocity integrates into the 16.16
    // coordinate, then both axes clear the low 15 bits to the 0x8000 grid.
    // Negative or zero velocity contributes nothing but still applies the grid.
    Point (*apply_velocity)(Point, i32 velocity_x, i32 velocity_y) noexcept = [](Point position, i32 velocity_x,
                                                                                 i32 velocity_y) noexcept {
        constexpr u32 kGridMask = 0xFFFF8000u;
        if (velocity_x > 0) {
            position.x = static_cast<i32>(static_cast<u32>(position.x) + static_cast<u32>(velocity_x));
        }
        position.x = static_cast<i32>(static_cast<u32>(position.x) & kGridMask);
        if (velocity_y > 0) {
            position.y = static_cast<i32>(static_cast<u32>(position.y) + static_cast<u32>(velocity_y));
        }
        position.y = static_cast<i32>(static_cast<u32>(position.y) & kGridMask);
        return position;
    };

    static constexpr i32 kFullScaleFixed = 0x10000;
    static constexpr u8 kNoCallbackIndex = 0xFFu;

    // Actor_ResetMotion restores the active work record and the independently
    // published current actor. Unnamed fields are cleared; full scale is 0x10000
    // and the absent callback index is 0xFF.
    ResetState (*reset)(ResetState) noexcept = [](ResetState) noexcept {
        ResetState state{};
        state.self.scale_x = kFullScaleFixed;
        state.self.scale_y = kFullScaleFixed;
        state.current.callback_index = kNoCallbackIndex;
        return state;
    };

    [[nodiscard]] bool Valid() const noexcept { return apply_velocity && reset; }
};

} // namespace bof3
