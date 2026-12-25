#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <optional>
#include <span>

namespace bof3 {

// World-map requests run before the normal field action. Button priorities
// still apply when a profile assigns two actions to the same button.
struct WorldMapControls {
    enum class Action : u8 { None, Enter, Spot, Banner, Camp, Guide };
    enum class Camp : u8 { Blocked, Region, Desert, DesertEvent };
    struct Input {
        bool on_map, enter, banner, camp, guide;
        bool at_spot, at_exit, crossing, has_guide;
    };
    struct Camping {
        bool locked, unavailable_form, desert, event;
    };

    struct Landmark {
        i32 x{}, y{};
        u32 area{}, selector{};
    };

    // Both lookups preserve table order when two rows match.
    [[nodiscard]] static constexpr usize FindRegion(std::span<const u32> areas, u32 current) noexcept {
        return static_cast<usize>(std::ranges::find(areas, current) - areas.begin());
    }

    [[nodiscard]] static constexpr std::optional<Landmark> FindLandmark(std::span<const Landmark> points, i32 x,
                                                                        i32 y) noexcept {
        for (auto point : points) {
            if (point.x == x && point.y == y) return point;
        }
        return std::nullopt;
    }

    decltype(&FindRegion) region{FindRegion};
    decltype(&FindLandmark) landmark{FindLandmark};
    static constexpr u32 kDefaultBannerCount = 3u;
    u32 banners{kDefaultBannerCount};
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

    [[nodiscard]] u32 NextBanner(u32 current) const noexcept { return current + 1 < banners ? current + 1 : 0; }
};
} // namespace bof3
