#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/encounter_layout.hpp>

namespace bof3 {

// Optional per-world modulation of the final field encounter distance. The
// callback sees the distance after the pacing rule and campaign percentage and
// is skipped when the percentage suppresses encounters. Context is a borrowed,
// non-owning handle owned by the host binding.
struct EncounterDistanceModifier {
    struct Context {
        void* owner{};
    };
    struct Callbacks {
        u32 (*field_distance)(Context context, u32 distance, bool running) noexcept = nullptr;
    };
    Context context{};
    Callbacks callbacks{};

    [[nodiscard]] bool Active() const noexcept { return callbacks.field_distance != nullptr; }

    [[nodiscard]] u32 Modulate(u32 distance, bool running) const noexcept {
        return callbacks.field_distance ? callbacks.field_distance(context, distance, running) : distance;
    }
};

// An encounter can be armed before the party changes zones. Keeping a roll
// only lowers the outstanding threshold and consumes no random value.
struct EncounterPacing {
    static constexpr u64 kWalkDistanceNumerator = 7u;
    static constexpr u64 kWalkDistanceDenominator = 10u;
    static constexpr u32 kDefaultPercent = 100u;
    static constexpr u32 kMaxPercent = 400u;
    static constexpr i32 kDefaultLastDrawTime = 240;

    EncounterLayout layout{};

    enum class Cadence : u8 { Free, Single, Double, Alternate };
    struct Beat {
        u32 moves{};
        bool ready{}, start{};
    };
    struct Progress {
        u32 steps{}, threshold{}, phase{};
        bool released{};

        void Arm(u32 value) noexcept {
            threshold = value;
            released = false;
        }

        // Combat temporarily owns the slot. Normal returns roll a new value,
        // but a defeat can jump straight to Continue without that roll.
        [[nodiscard]] u32 Release() noexcept {
            const auto prior = threshold;
            threshold = 0;
            released = true;
            return prior;
        }

        [[nodiscard]] Beat Actor(Cadence cadence, bool sample, bool start, bool pending) const noexcept {
            if (cadence == Cadence::Free) return {0, true, start};
            const u32 mask = cadence == Cadence::Alternate ? 2u : 1u;
            if (sample && ((steps ^ phase) & mask)) return {cadence == Cadence::Double ? 2u : 1u, true, false};
            return {0, false, start && pending};
        }
    };

    struct Zone {
        u32 left, top, right, bottom;
    };
    struct Threshold {
        u32 steps{};
        bool halve{};
    };
    struct Providers {
        void* ctx = nullptr;
        u32 (*random)(void* ctx);
        u32 (*party_size)(void* ctx);
        bool (*equipped)(void* ctx, u32 slot, bool mantle);
    };
    struct Approach {
        u32 distance{}, threshold{};
        i32 draw_time{};
        bool blocked{}, on_map{}, hidden{};
    };
    enum class Route : u8 { Wait, World, Field };

    static bool DefaultContains(Zone zone, u32 x, u32 y) noexcept;
    static Threshold DefaultArm(u32 base, u32 cap, u32 previous, bool keep, Providers providers);
    static u32 DefaultDistance(u32 steps, bool running) noexcept;
    static Route DefaultRoute(Approach a, i32 last_draw) noexcept;

    bool (*contains)(Zone, u32, u32) noexcept = &DefaultContains;
    Threshold (*arm)(u32, u32, u32, bool, Providers) = &DefaultArm;
    u32 (*distance)(u32, bool) noexcept = &DefaultDistance;
    u32 percent{kDefaultPercent};
    i32 last_draw_time{kDefaultLastDrawTime};
    EncounterDistanceModifier distance_modifier{};
    Route (*route)(Approach, i32) noexcept = &DefaultRoute;

    [[nodiscard]] u32 ScaledDistance(u32 value) const noexcept;
    [[nodiscard]] u32 FinalDistance(u32 steps, bool running) const noexcept;

    [[nodiscard]] Route DecideRoute(Approach a, i32 last_draw) const noexcept {
        return percent == 0u ? Route::Wait : route(a, last_draw);
    }

    [[nodiscard]] bool Valid() const noexcept {
        return percent <= kMaxPercent && contains && arm && distance && route && layout.roll_sides &&
               layout.probes_per_axis;
    }
};

} // namespace bof3
