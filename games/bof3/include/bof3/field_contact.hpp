#pragma once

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

    [[nodiscard]] bool valid() const noexcept { return personal && kick && push && talk && interact; }
};

} // namespace bof3
