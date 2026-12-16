#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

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

    struct Landmark {
        int x{}, y{};
        unsigned area{}, selector{};
    };

    // Both lookups preserve table order when two rows match.
    [[nodiscard]] static constexpr std::size_t find_region(std::span<const unsigned> areas, unsigned current) noexcept {
        return static_cast<std::size_t>(std::ranges::find(areas, current) - areas.begin());
    }

    [[nodiscard]] static constexpr std::optional<Landmark> find_landmark(std::span<const Landmark> points, int x,
                                                                         int y) noexcept {
        for (auto point : points) {
            if (point.x == x && point.y == y) return point;
        }
        return std::nullopt;
    }

    decltype(&find_region) region{find_region};
    decltype(&find_landmark) landmark{find_landmark};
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
