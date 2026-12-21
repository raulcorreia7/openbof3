#pragma once

#include <bof3/walk_step.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace bof3 {

// A route wait belongs to the actor that received the script request. Terrain
// probes may change the active actor, so decisions consume the latest observations.
struct RouteWait {
    using Facing = WalkStep::Facing;
    enum class Step : std::uint8_t { Blocked, Restore, Move, Resume };
    enum class Motion : std::uint8_t { Keep, Slope, Stop, Update };

    struct Timer {
        unsigned remaining{};
        bool resume{};
    };

    struct Contact {
        bool clear{}, walking{}, waiting{}, scripted{};
    };

    struct Activity {
        bool slope{}, walking{}, moving{}, locked{}, unset{}, matches{};
    };

    struct Update {
        Motion action{};
        bool moving{}, reset{};
    };

    Timer (*advance)(unsigned) noexcept = [](unsigned ticks) noexcept { return Timer{ticks ? ticks - 1 : 0, !ticks}; };

    Facing (*alternative)(Facing, std::span<const std::uint8_t>, std::size_t) noexcept =
        [](Facing, std::span<const std::uint8_t> preferred, std::size_t attempt) noexcept {
            if (attempt >= preferred.size() || preferred[attempt] >= static_cast<unsigned>(Facing::None))
                return Facing::None;
            return static_cast<Facing>(preferred[attempt]);
        };

    Facing (*rotate)(Facing) noexcept = [](Facing facing) noexcept {
        constexpr auto count = static_cast<unsigned>(Facing::None);
        if (facing >= Facing::None) return Facing::None;
        return static_cast<Facing>((static_cast<unsigned>(facing) + count / 4) % count);
    };

    Step (*respond)(Contact) noexcept = [](Contact contact) noexcept {
        if (!contact.clear || !contact.walking) return Step::Blocked;
        if (!contact.waiting) return Step::Move;
        return contact.scripted ? Step::Restore : Step::Resume;
    };

    Update (*synchronize)(Activity) noexcept = [](Activity activity) noexcept {
        if (activity.slope) return Update{activity.walking && activity.moving ? Motion::Slope : Motion::Keep};
        if (activity.locked) return Update{Motion::Stop};
        return Update{Motion::Update, activity.unset || !activity.matches, activity.unset};
    };

    [[nodiscard]] bool valid() const noexcept { return advance && alternative && rotate && respond && synchronize; }
};

} // namespace bof3
