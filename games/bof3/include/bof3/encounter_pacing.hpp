#pragma once

#include <bof3/encounter_layout.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

namespace bof3 {

// An encounter can be armed before the party changes zones. Keeping a roll
// only lowers the outstanding threshold and consumes no random value.
struct EncounterPacing {
    EncounterLayout layout{};

    enum class Cadence : std::uint8_t { Free, Single, Double, Alternate };
    struct Beat {
        unsigned moves;
        bool ready, start;
    };
    struct Progress {
        unsigned steps{}, threshold{}, phase{};
        bool released{};

        void arm(unsigned value) noexcept {
            threshold = value;
            released = false;
        }

        // Combat temporarily owns the slot. Normal returns roll a new value,
        // but a defeat can jump straight to Continue without that roll.
        [[nodiscard]] unsigned release() noexcept {
            const auto prior = threshold;
            threshold = 0;
            released = true;
            return prior;
        }

        [[nodiscard]] Beat actor(Cadence cadence, bool sample, bool start, bool pending) const noexcept {
            if (cadence == Cadence::Free) return {0, true, start};
            const unsigned mask = cadence == Cadence::Alternate ? 2u : 1u;
            if (sample && ((steps ^ phase) & mask)) return {cadence == Cadence::Double ? 2u : 1u, true, false};
            return {0, false, start && pending};
        }
    };

    struct Zone {
        unsigned left, top, right, bottom;
    };
    struct Threshold {
        unsigned steps{};
        bool halve{};
    };
    struct Providers {
        unsigned (*random)();
        unsigned (*party_size)();
        bool (*equipped)(unsigned slot, bool mantle);
    };
    struct Approach {
        unsigned distance, threshold;
        int draw_time;
        bool blocked, on_map, hidden;
    };
    enum class Route : std::uint8_t { Wait, World, Field };

    bool (*contains)(Zone, unsigned, unsigned) noexcept = [](Zone zone, unsigned x, unsigned y) noexcept {
        return zone.left <= x && x <= zone.right && zone.top <= y && y <= zone.bottom;
    };
    Threshold (*arm)(unsigned, unsigned, unsigned, bool, Providers) = [](unsigned base, unsigned cap, unsigned previous,
                                                                         bool keep, Providers providers) -> Threshold {
        if (!base) return {};
        if (keep && previous) return {std::min(base, previous)};
        unsigned steps = base + std::min(cap, providers.random());
        const unsigned count = providers.party_size();
        // Each accessory gets a separate, short-circuiting pass over field order.
        const auto worn = [&](bool mantle) {
            for (unsigned i = 0; i < count; ++i) {
                if (providers.equipped(i, mantle)) return true;
            }
            return false;
        };
        if (worn(true)) steps *= 2;
        return {steps, worn(false)};
    };
    unsigned (*distance)(unsigned, bool) noexcept = [](unsigned steps, bool running) noexcept {
        return running ? steps : static_cast<unsigned>(std::uint64_t{steps} * 7 / 10);
    };
    unsigned percent{100};
    int last_draw_time{240};
    Route (*route)(Approach, int) noexcept = [](Approach a, int last_draw) noexcept {
        if (a.distance < a.threshold || a.blocked || a.hidden || (!a.on_map && a.draw_time > last_draw))
            return Route::Wait;
        return a.on_map ? Route::World : Route::Field;
    };

    [[nodiscard]] unsigned scaled_distance(unsigned value) const noexcept {
        if (percent == 100u) return value;
        if (percent == 0u) return 0u;
        const auto scaled = static_cast<std::uint64_t>(value) * percent / 100u;
        return static_cast<unsigned>(std::min<std::uint64_t>(scaled, std::numeric_limits<unsigned>::max()));
    }

    [[nodiscard]] Route decide_route(Approach a, int last_draw) const noexcept {
        return percent == 0u ? Route::Wait : route(a, last_draw);
    }

    [[nodiscard]] bool valid() const noexcept {
        return percent <= 400u && contains && arm && distance && route && layout.roll_sides && layout.probes_per_axis;
    }
};

} // namespace bof3
