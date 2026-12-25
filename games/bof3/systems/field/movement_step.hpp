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

    static InitSetup DefaultInit(u8 size, i8 dir_x, i8 dir_y, i16 vz_start) noexcept;
    static bool DefaultCameraOwner(u32 owner) noexcept;
    static Velocity DefaultInitVelocity(i8 dir_x, i8 dir_y, u8 counter, u8 span) noexcept;
    static Camera DefaultInitCamera(u8 size, i8 dir_x, i8 dir_y, i32 party_x, i32 party_y) noexcept;
    static Advance DefaultAdvance(StepInput state) noexcept;
    static Surface DefaultSurface(SurfaceInput state) noexcept;
    static Refresh DefaultRefresh(u8 counter, u8 param) noexcept;
    static Restart DefaultRestart(u8 param, u8 scale) noexcept;

    InitSetup (*init)(u8 size, i8 dir_x, i8 dir_y, i16 vz_start) noexcept = &DefaultInit;
    bool (*camera_owner)(u32 owner) noexcept = &DefaultCameraOwner;
    Velocity (*init_velocity)(i8 dir_x, i8 dir_y, u8 counter, u8 span) noexcept = &DefaultInitVelocity;
    Camera (*init_camera)(u8 size, i8 dir_x, i8 dir_y, i32 party_x, i32 party_y) noexcept = &DefaultInitCamera;
    Advance (*advance)(StepInput) noexcept = &DefaultAdvance;
    Surface (*surface)(SurfaceInput) noexcept = &DefaultSurface;
    Refresh (*refresh)(u8 counter, u8 param) noexcept = &DefaultRefresh;
    Restart (*restart)(u8 param, u8 scale) noexcept = &DefaultRestart;

    [[nodiscard]] bool Valid() const noexcept {
        return init && camera_owner && init_velocity && init_camera && advance && surface && refresh && restart;
    }
};

} // namespace bof3
