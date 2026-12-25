#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Per-world actor movement routing policy. The switches and per-tick pitch update
// are pure over explicit state; the C projection keeps the live callbacks and
// applies these results in the original order.
struct MovementStep {
    enum class Refresh : u8 { None = 0, Restart = 1, Finish = 2 };

    static constexpr u32 kStepScaleBase = 16u;
    static constexpr i32 kVerticalFixedScale = 256;
    static constexpr i32 kVerticalFixedShift = 8;
    static constexpr u32 kByteMask = 0xFFu;
    static constexpr u32 kCameraOwnerId = 2u;
    static constexpr i32 kHalfCellFixed = 0x8000;
    static constexpr i32 kCameraSpeedScale = 8;
    static constexpr u8 kNoLandingScript = 0xFFu;
    static constexpr u8 kMirrorPreserveMode = 6u;

    struct InitSetup {
        bool active{};
        u8 timer{}, span{}, param{}, counter{};
        i32 vel_z{};

        bool operator==(const InitSetup&) const = default;
    };

    struct Velocity {
        i32 x{}, y{};

        bool operator==(const Velocity&) const = default;
    };

    struct Camera {
        i16 speed{}, height_delta{};
        i32 scroll_x{}, scroll_y{};

        bool operator==(const Camera&) const = default;
    };

    struct StepInput {
        i32 pos_x{}, pos_y{};
        i16 pos_z{};
        i32 vel_x{}, vel_y{}, vel_z{};
        u8 counter{};
        i16 vz_delta{};

        bool operator==(const StepInput&) const = default;
    };

    struct Advance {
        i32 pos_x{}, pos_y{};
        i16 pos_z{};
        u8 counter{};
        i32 vel_z{};

        bool operator==(const Advance&) const = default;
    };

    struct SurfaceInput {
        i32 vel_z{};
        i16 height{}, pos_z{};
        i32 start_vel_z{};
        u8 landing_script{}, flags{}, mode{};

        bool operator==(const SurfaceInput&) const = default;
    };

    struct Surface {
        i16 pos_z{};
        bool clamped{}, stop{}, landing{}, set_mirror{};
        u8 mirror{};

        bool operator==(const Surface&) const = default;
    };

    struct Restart {
        u8 counter{}, param{};

        bool operator==(const Restart&) const = default;
    };

    // A zero route scale cancels initialization before any actor write.
    InitSetup (*init)(u8 size, i8 dir_x, i8 dir_y, i16 vz_start) noexcept = [](u8 size, i8 dir_x, i8 dir_y,
                                                                               i16 vz_start) noexcept {
        InitSetup result{};
        if (size == 0) return result;

        const auto abs_x = dir_x < 0 ? -static_cast<i32>(dir_x) : static_cast<i32>(dir_x);
        const auto abs_y = dir_y < 0 ? -static_cast<i32>(dir_y) : static_cast<i32>(dir_y);
        const auto span = abs_x >= abs_y ? abs_x : abs_y;
        result.active = true;
        result.timer = 0;
        result.span = static_cast<u8>(span);
        result.param = static_cast<u8>(span != 0 ? span - 1 : 0);
        result.counter = static_cast<u8>(kStepScaleBase / size);
        result.vel_z = static_cast<i32>(vz_start) * kVerticalFixedScale;
        return result;
    };

    // Owner 2 routes the step into the area camera scroll instead of actor velocity.
    bool (*camera_owner)(u32 owner) noexcept = [](u32 owner) noexcept { return (owner & kByteMask) == kCameraOwnerId; };

    // The divisor uses the actor counter after the owner callback observes it.
    Velocity (*init_velocity)(i8 dir_x, i8 dir_y, u8 counter, u8 span) noexcept = [](i8 dir_x, i8 dir_y, u8 counter,
                                                                                     u8 span) noexcept {
        if (span == 0) return Velocity{};
        const auto divisor = static_cast<i32>(counter) * static_cast<i32>(span);
        return Velocity{static_cast<i32>(dir_x) * kHalfCellFixed / divisor,
                        static_cast<i32>(dir_y) * kHalfCellFixed / divisor};
    };

    Camera (*init_camera)(u8 size, i8 dir_x, i8 dir_y, i32 party_x,
                          i32 party_y) noexcept = [](u8 size, i8 dir_x, i8 dir_y, i32 party_x, i32 party_y) noexcept {
        Camera result{};
        result.speed = static_cast<i16>(static_cast<i32>(size) * kCameraSpeedScale);
        result.height_delta = 0;
        result.scroll_x =
            static_cast<i32>(static_cast<u32>(party_x) + static_cast<u32>(static_cast<i32>(dir_x) * kHalfCellFixed));
        result.scroll_y =
            static_cast<i32>(static_cast<u32>(party_y) + static_cast<u32>(static_cast<i32>(dir_y) * kHalfCellFixed));
        return result;
    };

    // Planar positions wrap as 32-bit words, z keeps the high integer half as a
    // signed 16-bit word, and the vertical speed advances after this step's shift.
    Advance (*advance)(StepInput) noexcept = [](StepInput state) noexcept {
        Advance result{};
        result.pos_x = static_cast<i32>(static_cast<u32>(state.pos_x) + static_cast<u32>(state.vel_x));
        result.pos_y = static_cast<i32>(static_cast<u32>(state.pos_y) + static_cast<u32>(state.vel_y));
        const auto dz = state.vel_z >> kVerticalFixedShift;
        result.pos_z = static_cast<i16>(static_cast<u16>(static_cast<i32>(state.pos_z) + dz));
        result.counter = static_cast<u8>(state.counter - 1u);
        result.vel_z =
            static_cast<i32>(static_cast<u32>(state.vel_z) + static_cast<u32>(static_cast<i32>(state.vz_delta)));
        return result;
    };

    // Landing flags apply after the height sample. A ground hit with flags bit 1
    // stops before landing selection, while mode 6 preserves the mirror byte.
    Surface (*surface)(SurfaceInput) noexcept = [](SurfaceInput state) noexcept {
        Surface result{};
        result.pos_z = state.pos_z;
        result.mirror = static_cast<u8>(state.flags & 1u);
        if (state.vel_z < 0 && state.height > state.pos_z) {
            result.clamped = true;
            result.pos_z = state.height;
            if ((state.flags & 2u) != 0) {
                result.stop = true;
                return result;
            }
        }
        if (state.vel_z <= 0 && state.start_vel_z >= 0 && state.landing_script != kNoLandingScript) {
            result.landing = true;
            if (state.mode != kMirrorPreserveMode) result.set_mirror = true;
        }
        return result;
    };

    // A running counter blocks refresh; zero selects a new hold or final velocity.
    Refresh (*refresh)(u8 counter, u8 param) noexcept = [](u8 counter, u8 param) noexcept {
        if (counter != 0) return Refresh::None;
        return param != 0 ? Refresh::Restart : Refresh::Finish;
    };

    Restart (*restart)(u8 param, u8 scale) noexcept = [](u8 param, u8 scale) noexcept {
        return Restart{static_cast<u8>(kStepScaleBase / scale), static_cast<u8>(param - 1u)};
    };

    [[nodiscard]] bool Valid() const noexcept {
        return init && camera_owner && init_velocity && init_camera && advance && surface && refresh && restart;
    }
};

} // namespace bof3
