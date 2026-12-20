#pragma once

#include <cstdint>

namespace bof3 {

// Per-world actor movement routing policy. The switches and per-tick pitch update
// are pure over explicit state; the C projection keeps the live callbacks and
// applies these results in the original order.
struct MovementStep {
    enum class Refresh : std::uint8_t { None = 0, Restart = 1, Finish = 2 };

    struct InitSetup {
        bool active{};
        std::uint8_t timer{}, span{}, param{}, counter{};
        std::int32_t vel_z{};

        bool operator==(const InitSetup&) const = default;
    };

    struct Velocity {
        std::int32_t x{}, y{};

        bool operator==(const Velocity&) const = default;
    };

    struct Camera {
        std::int16_t speed{}, height_delta{};
        std::int32_t scroll_x{}, scroll_y{};

        bool operator==(const Camera&) const = default;
    };

    struct StepInput {
        std::int32_t pos_x{}, pos_y{};
        std::int16_t pos_z{};
        std::int32_t vel_x{}, vel_y{}, vel_z{};
        std::uint8_t counter{};
        std::int16_t vz_delta{};

        bool operator==(const StepInput&) const = default;
    };

    struct Advance {
        std::int32_t pos_x{}, pos_y{};
        std::int16_t pos_z{};
        std::uint8_t counter{};
        std::int32_t vel_z{};

        bool operator==(const Advance&) const = default;
    };

    struct SurfaceInput {
        std::int32_t vel_z{};
        std::int16_t height{}, pos_z{};
        std::int32_t start_vel_z{};
        std::uint8_t landing_script{}, flags{}, mode{};

        bool operator==(const SurfaceInput&) const = default;
    };

    struct Surface {
        std::int16_t pos_z{};
        bool clamped{}, stop{}, landing{}, set_mirror{};
        std::uint8_t mirror{};

        bool operator==(const Surface&) const = default;
    };

    struct Restart {
        std::uint8_t counter{}, param{};

        bool operator==(const Restart&) const = default;
    };

    // A zero route scale cancels initialization before any actor write.
    InitSetup (*init)(std::uint8_t size, std::int8_t dir_x, std::int8_t dir_y, std::int16_t vz_start) noexcept =
        [](std::uint8_t size, std::int8_t dir_x, std::int8_t dir_y, std::int16_t vz_start) noexcept {
            InitSetup result{};
            if (size == 0) return result;

            const auto abs_x = dir_x < 0 ? -static_cast<std::int32_t>(dir_x) : static_cast<std::int32_t>(dir_x);
            const auto abs_y = dir_y < 0 ? -static_cast<std::int32_t>(dir_y) : static_cast<std::int32_t>(dir_y);
            const auto span = abs_x >= abs_y ? abs_x : abs_y;
            result.active = true;
            result.timer = 0;
            result.span = static_cast<std::uint8_t>(span);
            result.param = static_cast<std::uint8_t>(span != 0 ? span - 1 : 0);
            result.counter = static_cast<std::uint8_t>(16u / size);
            result.vel_z = static_cast<std::int32_t>(vz_start) * 256;
            return result;
        };

    // Owner 2 routes the step into the area camera scroll instead of actor velocity.
    bool (*camera_owner)(unsigned owner) noexcept = [](unsigned owner) noexcept { return (owner & 0xFFu) == 2u; };

    // The divisor uses the actor counter after the owner callback observes it.
    Velocity (*init_velocity)(std::int8_t dir_x, std::int8_t dir_y, std::uint8_t counter, std::uint8_t span) noexcept =
        [](std::int8_t dir_x, std::int8_t dir_y, std::uint8_t counter, std::uint8_t span) noexcept {
            if (span == 0) return Velocity{};
            const auto divisor = static_cast<std::int32_t>(counter) * static_cast<std::int32_t>(span);
            return Velocity{static_cast<std::int32_t>(dir_x) * 0x8000 / divisor,
                            static_cast<std::int32_t>(dir_y) * 0x8000 / divisor};
        };

    Camera (*init_camera)(std::uint8_t size, std::int8_t dir_x, std::int8_t dir_y, std::int32_t party_x,
                          std::int32_t party_y) noexcept = [](std::uint8_t size, std::int8_t dir_x, std::int8_t dir_y,
                                                              std::int32_t party_x, std::int32_t party_y) noexcept {
        Camera result{};
        result.speed = static_cast<std::int16_t>(static_cast<std::int32_t>(size) * 8);
        result.height_delta = 0;
        result.scroll_x =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(party_x) +
                                      static_cast<std::uint32_t>(static_cast<std::int32_t>(dir_x) * 0x8000));
        result.scroll_y =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(party_y) +
                                      static_cast<std::uint32_t>(static_cast<std::int32_t>(dir_y) * 0x8000));
        return result;
    };

    // Planar positions wrap as 32-bit words, z keeps the high integer half as a
    // signed 16-bit word, and the vertical speed advances after this step's shift.
    Advance (*advance)(StepInput) noexcept = [](StepInput state) noexcept {
        Advance result{};
        result.pos_x = static_cast<std::int32_t>(static_cast<std::uint32_t>(state.pos_x) +
                                                 static_cast<std::uint32_t>(state.vel_x));
        result.pos_y = static_cast<std::int32_t>(static_cast<std::uint32_t>(state.pos_y) +
                                                 static_cast<std::uint32_t>(state.vel_y));
        const auto dz = state.vel_z >> 8;
        result.pos_z =
            static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::int32_t>(state.pos_z) + dz));
        result.counter = static_cast<std::uint8_t>(state.counter - 1u);
        result.vel_z = static_cast<std::int32_t>(static_cast<std::uint32_t>(state.vel_z) +
                                                 static_cast<std::uint32_t>(static_cast<std::int32_t>(state.vz_delta)));
        return result;
    };

    // Landing flags apply after the height sample. A ground hit with flags bit 1
    // stops before landing selection, while mode 6 preserves the mirror byte.
    Surface (*surface)(SurfaceInput) noexcept = [](SurfaceInput state) noexcept {
        Surface result{};
        result.pos_z = state.pos_z;
        result.mirror = static_cast<std::uint8_t>(state.flags & 1u);
        if (state.vel_z < 0 && state.height > state.pos_z) {
            result.clamped = true;
            result.pos_z = state.height;
            if ((state.flags & 2u) != 0) {
                result.stop = true;
                return result;
            }
        }
        if (state.vel_z <= 0 && state.start_vel_z >= 0 && state.landing_script != 0xFFu) {
            result.landing = true;
            if (state.mode != 6u) result.set_mirror = true;
        }
        return result;
    };

    // A running counter blocks refresh; zero selects a new hold or final velocity.
    Refresh (*refresh)(std::uint8_t counter, std::uint8_t param) noexcept = [](std::uint8_t counter,
                                                                               std::uint8_t param) noexcept {
        if (counter != 0) return Refresh::None;
        return param != 0 ? Refresh::Restart : Refresh::Finish;
    };

    Restart (*restart)(std::uint8_t param, std::uint8_t scale) noexcept = [](std::uint8_t param,
                                                                             std::uint8_t scale) noexcept {
        return Restart{static_cast<std::uint8_t>(0x10u / scale), static_cast<std::uint8_t>(param - 1u)};
    };

    [[nodiscard]] bool valid() const noexcept {
        return init && camera_owner && init_velocity && init_camera && advance && surface && refresh && restart;
    }
};

} // namespace bof3
