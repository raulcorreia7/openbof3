#pragma once

#include <bof3/field_path.hpp>

#include <cstdint>

namespace bof3 {

// A field interaction may adjust the leader's facing. The second actor
// search and examination each start from the original facing.
struct FieldContact {
    enum class Role : std::uint8_t { Other, Garr, Rei, Teepo, Peco, Pajamas, Whelp };
    enum class Push : std::uint8_t { None, Hold, Start };
    enum class Talk : std::uint8_t { Ignore, Route, Silent, Direct, Alternate };
    struct Providers {
        unsigned facing;
        int (*actor)(unsigned facing, int adjust);
        int (*event)();
        int (*inspect)(unsigned facing);
    };

    struct Body {
        FieldPath::Point position{};
        int height{};
        unsigned reach{};
    };
    struct Motion {
        Body body{};
        FieldPath::Point velocity{};
        unsigned ticks{};
    };
    struct Bounds {
        unsigned floor_tolerance{256};
        unsigned height_per_reach{128};
    } bounds;

    [[nodiscard]] int floor_height(int actor, int floor) const noexcept {
        return std::abs(static_cast<double>(actor) - floor) > bounds.floor_tolerance ? actor : floor;
    }

    // Test the destination of the current stride, even when the actor is still in motion.
    bool (*overlap)(Bounds, const FieldPath&, Body, Motion) noexcept = [](Bounds limits, const FieldPath& path,
                                                                          Body probe, Motion target) noexcept {
        const double reach = static_cast<double>(probe.reach) + target.body.reach;
        const double gap = std::abs(static_cast<double>(probe.height) - target.body.height);
        if (gap > limits.floor_tolerance + reach * limits.height_per_reach) return false;
        const FieldPath::Point end{target.body.position.x + target.velocity.x * target.ticks,
                                   target.body.position.y + target.velocity.y * target.ticks};
        return !path.separated(probe.position, end, probe.reach, target.body.reach);
    };

    enum class Search : std::uint8_t { Actor, Party, Facing };
    struct Candidate {
        Motion motion;
        bool active{}, self{}, hidden{};
    };

    // Occupancy excludes the caller. A facing probe signals every responsive actor,
    // including the caller if its projected stride intersects the probe.
    template <typename Read, typename Signal>
    [[nodiscard]] int search(const FieldPath& path, Body probe, Search kind, unsigned count, Read read,
                             Signal signal) const {
        int found = -1;
        for (unsigned i = 0; i < count; ++i) {
            const auto target = read(i);
            if (!target.active || (kind != Search::Facing && target.self) || (kind != Search::Party && target.hidden))
                continue;
            if (!overlap(bounds, path, probe, target.motion)) continue;
            if (kind != Search::Facing) return static_cast<int>(i);
            signal(i);
            found = static_cast<int>(i);
        }
        return found;
    }

    unsigned push_ticks{16};
    bool (*personal)(Role, bool, bool) noexcept = [](Role role, bool pressed, bool on_map) noexcept {
        return pressed && !on_map && role != Role::Garr && role != Role::Rei && role != Role::Pajamas &&
               role != Role::Whelp;
    };
    bool (*kick)(Role, bool, bool) noexcept = [](Role role, bool straight, bool running) noexcept {
        return straight && running && (role == Role::Teepo || role == Role::Peco);
    };
    Push (*push)(Role, bool, unsigned, unsigned) noexcept = [](Role role, bool straight, unsigned elapsed,
                                                               unsigned required) noexcept {
        if (role != Role::Garr || !straight) return Push::None;
        return elapsed == required ? Push::Start : Push::Hold;
    };

    Talk (*talk)(bool, bool, bool, bool) noexcept = [](bool scripted, bool silent, bool on_map,
                                                       bool alternate) noexcept {
        if (scripted) return Talk::Route;
        // Silent actors still enter the conversation task on the map.
        if (silent) return Talk::Silent;
        if (on_map) return Talk::Ignore;
        return alternate ? Talk::Alternate : Talk::Direct;
    };

    bool (*interact)(bool, bool, Providers) noexcept = [](bool cooling, bool pressed, Providers probes) noexcept {
        return !cooling && pressed &&
               (probes.actor(probes.facing, 1) || probes.actor(probes.facing, 0) || probes.event() ||
                probes.inspect(probes.facing));
    };

    [[nodiscard]] bool valid() const noexcept { return overlap && personal && kick && push && talk && interact; }
};

} // namespace bof3
