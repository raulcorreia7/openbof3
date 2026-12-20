#pragma once

#include <cstdint>

namespace bof3 {

// Actor motion integration and reset. Every input and output is explicit so a
// world can replace either decision without touching the actor record layout.
struct ActorMotion {
    struct Point {
        std::int32_t x{}, y{};

        bool operator==(const Point&) const = default;
    };

    struct SelfState {
        std::uint8_t var0{}, var1{}, active_flags{}, counter{}, timer{};
        std::int32_t scale_x{}, scale_y{}, angle_x{}, angle_y{}, angle_z{};

        bool operator==(const SelfState&) const = default;
    };

    struct CurrentState {
        std::uint8_t interaction_flags{}, timer_75{}, script_count{}, target_direction{}, callback_index{},
            move_timer{};
        std::uint16_t script_cursor{}, roll_90{};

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
    Point (*apply_velocity)(Point, std::int32_t velocity_x, std::int32_t velocity_y) noexcept =
        [](Point position, std::int32_t velocity_x, std::int32_t velocity_y) noexcept {
            constexpr std::uint32_t grid_mask = 0xFFFF8000u;
            if (velocity_x > 0) {
                position.x = static_cast<std::int32_t>(static_cast<std::uint32_t>(position.x) +
                                                       static_cast<std::uint32_t>(velocity_x));
            }
            position.x = static_cast<std::int32_t>(static_cast<std::uint32_t>(position.x) & grid_mask);
            if (velocity_y > 0) {
                position.y = static_cast<std::int32_t>(static_cast<std::uint32_t>(position.y) +
                                                       static_cast<std::uint32_t>(velocity_y));
            }
            position.y = static_cast<std::int32_t>(static_cast<std::uint32_t>(position.y) & grid_mask);
            return position;
        };

    // Actor_ResetMotion restores the active work record and the independently
    // published current actor. Unnamed fields are cleared; full scale is 0x10000
    // and the absent callback index is 0xFF.
    ResetState (*reset)(ResetState) noexcept = [](ResetState) noexcept {
        ResetState state{};
        state.self.scale_x = 0x10000;
        state.self.scale_y = 0x10000;
        state.current.callback_index = 0xFF;
        return state;
    };

    [[nodiscard]] bool valid() const noexcept { return apply_velocity && reset; }
};

} // namespace bof3
