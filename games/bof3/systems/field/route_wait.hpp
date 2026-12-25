#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_step.hpp>

#include <span>

namespace bof3 {

// A route wait belongs to the actor that received the script request. Terrain
// probes may change the active actor, so decisions consume the latest observations.
struct RouteWait {
    using Facing = WalkStep::Facing;
    enum class Step : u8 { Blocked, Restore, Move, Resume };
    enum class Motion : u8 { Keep, Slope, Stop, Update };

    struct Timer {
        u32 remaining{};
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

    Timer (*advance)(u32) noexcept = [](u32 ticks) noexcept { return Timer{ticks ? ticks - 1 : 0, !ticks}; };

    Facing (*alternative)(Facing, std::span<const u8>, usize) noexcept = [](Facing, std::span<const u8> preferred,
                                                                            usize attempt) noexcept {
        if (attempt >= preferred.size() || preferred[attempt] >= static_cast<u32>(Facing::None)) return Facing::None;
        return static_cast<Facing>(preferred[attempt]);
    };

    Facing (*rotate)(Facing) noexcept = [](Facing facing) noexcept {
        constexpr auto kCount = static_cast<u32>(Facing::None);
        constexpr u32 kQuarterTurnDivisor = 4u;
        if (facing >= Facing::None) return Facing::None;
        return static_cast<Facing>((static_cast<u32>(facing) + kCount / kQuarterTurnDivisor) % kCount);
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

    [[nodiscard]] bool Valid() const noexcept { return advance && alternative && rotate && respond && synchronize; }
};

} // namespace bof3
