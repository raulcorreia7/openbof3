#pragma once

#include <bof3/systems/field/field_path.hpp>
#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// A field interaction may adjust the leader's facing. The second actor
// search and examination each start from the original facing.
struct FieldContact {
    enum class Role : u8 { Other, Garr, Rei, Teepo, Peco, Pajamas, Whelp };
    enum class Push : u8 { None, Hold, Start };
    enum class Talk : u8 { Ignore, Route, Silent, Direct, Alternate };
    struct Providers {
        u32 facing{};
        i32 (*actor)(u32 facing, i32 adjust) = [](u32, i32) { return i32{}; };
        i32 (*event)() = []() { return i32{}; };
        i32 (*inspect)(u32 facing) = [](u32) { return i32{}; };
    };

    struct Body {
        FieldPath::Point position{};
        i32 height{};
        u32 reach{};
    };
    struct Motion {
        Body body{};
        FieldPath::Point velocity{};
        u32 ticks{};
    };
    struct Bounds {
        static constexpr u32 kDefaultFloorTolerance = 256u;
        static constexpr u32 kDefaultHeightPerReach = 128u;
        u32 floor_tolerance{kDefaultFloorTolerance};
        u32 height_per_reach{kDefaultHeightPerReach};
    } bounds;

    [[nodiscard]] i32 FloorHeight(i32 actor, i32 floor) const noexcept {
        return std::abs(static_cast<f64>(actor) - floor) > bounds.floor_tolerance ? actor : floor;
    }

    // Test the destination of the current stride, even when the actor is still in motion.
    bool (*overlap)(Bounds, const FieldPath&, Body, Motion) noexcept = [](Bounds limits, const FieldPath& path,
                                                                          Body probe, Motion target) noexcept {
        const f64 reach = static_cast<f64>(probe.reach) + target.body.reach;
        const f64 gap = std::abs(static_cast<f64>(probe.height) - target.body.height);
        if (gap > limits.floor_tolerance + reach * limits.height_per_reach) return false;
        const FieldPath::Point end{target.body.position.x + target.velocity.x * target.ticks,
                                   target.body.position.y + target.velocity.y * target.ticks};
        return !path.separated(probe.position, end, probe.reach, target.body.reach);
    };

    enum class Search : u8 { Actor, Party, Facing };
    struct Candidate {
        Motion motion;
        bool active{}, self{}, hidden{};
    };

    // Occupancy excludes the caller. A facing probe signals every responsive actor,
    // including the caller if its projected stride intersects the probe.
    template <typename Read, typename Signal>
    [[nodiscard]] i32 Search(const FieldPath& path, Body probe, Search kind, u32 count, Read read,
                             Signal signal) const {
        i32 found = -1;
        for (u32 i = 0; i < count; ++i) {
            const auto target = read(i);
            if (!target.active || (kind != Search::Facing && target.self) || (kind != Search::Party && target.hidden))
                continue;
            if (!overlap(bounds, path, probe, target.motion)) continue;
            if (kind != Search::Facing) return static_cast<i32>(i);
            signal(i);
            found = static_cast<i32>(i);
        }
        return found;
    }

    static constexpr u32 kDefaultPushTicks = 16u;
    u32 push_ticks{kDefaultPushTicks};
    bool (*personal)(Role, bool, bool) noexcept = [](Role role, bool pressed, bool on_map) noexcept {
        return pressed && !on_map && role != Role::Garr && role != Role::Rei && role != Role::Pajamas &&
               role != Role::Whelp;
    };
    bool (*kick)(Role, bool, bool) noexcept = [](Role role, bool straight, bool running) noexcept {
        return straight && running && (role == Role::Teepo || role == Role::Peco);
    };
    Push (*push)(Role, bool, u32, u32) noexcept = [](Role role, bool straight, u32 elapsed, u32 required) noexcept {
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

    [[nodiscard]] bool Valid() const noexcept { return overlap && personal && kick && push && talk && interact; }
};

} // namespace bof3
