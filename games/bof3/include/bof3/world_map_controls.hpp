#pragma once

#include <cstdint>

namespace bof3 {

// World-map requests run before the normal field action. Button priorities
// still apply when a profile assigns two actions to the same button.
struct WorldMapControls {
    enum class Action : std::uint8_t { None, Enter, Spot, Banner, Camp, Guide };
    enum class Camp : std::uint8_t { Blocked, Region, Desert, DesertEvent };
    struct Input {
        bool on_map, enter, banner, camp, guide;
        bool at_spot, at_exit, crossing, has_guide;
    };
    struct Camping {
        bool locked, unavailable_form, desert, event;
    };

    unsigned banners{3};
    Action (*choose)(Input) noexcept = [](Input in) noexcept {
        if (!in.on_map) return Action::None;
        if (in.enter) {
            if (in.at_spot) return Action::Spot;
            return in.at_exit || in.crossing ? Action::Enter : Action::None;
        }
        if (in.banner) return Action::Banner;
        if (in.camp) return Action::Camp;
        return in.guide && in.has_guide ? Action::Guide : Action::None;
    };
    Camp (*camp)(Camping) noexcept = [](Camping in) noexcept {
        if (in.locked || in.unavailable_form) return Camp::Blocked;
        if (!in.desert) return Camp::Region;
        return in.event ? Camp::DesertEvent : Camp::Desert;
    };

    [[nodiscard]] unsigned next_banner(unsigned current) const noexcept {
        return current + 1 < banners ? current + 1 : 0;
    }
};
} // namespace bof3
