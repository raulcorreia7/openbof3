#pragma once

#include "late_adult_types.hpp"

namespace bof3::story::late_adult {

inline constexpr i32 kLiftScrollWrapStartX = 0x77FF;
inline constexpr i32 kLiftScrollWrapResetX = 0x63FF;

struct CaerXhanState {
    bool entered_city = false;
    bool honey_room_visited = false;
    bool power_restored = false;
    bool lock_released = false;
    bool lift_started = false;
    bool lift_ride_wrapped = false;
    bool arrived_myria_station = false;
    u32 wrap_count = 0u;
    i32 camera_x = kLiftScrollWrapStartX;
};

// SCENA17 logical chapter: Caer Xhan ruined city, lift/power restoration,
// Orbital Elevator climb (reusing domain::scenario::desert_lift::StepCaerXhanLift),
// and Myria Station arrival.
class CaerXhanChapter {
public:
    static void Reset(CaerXhanState& state) noexcept;

    static void RestorePower(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void BeginLiftSequence(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    static void NotifyLiftScrollWrap(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb) noexcept;

    [[nodiscard]] static bool HandleAreaEntry(CaerXhanState& state, LateAdultContext& ctx, const ChapterCallbacks& cb,
                                              u16 area_id) noexcept;

    [[nodiscard]] static ChapterStatus Step(CaerXhanState& state, LateAdultContext& ctx,
                                            const ChapterCallbacks& cb) noexcept;
};

} // namespace bof3::story::late_adult
