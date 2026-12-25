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

    static Timer DefaultAdvance(u32 ticks) noexcept;
    static Facing DefaultAlternative(Facing, std::span<const u8> preferred, usize attempt) noexcept;
    static Facing DefaultRotate(Facing facing) noexcept;
    static Step DefaultRespond(Contact contact) noexcept;
    static Update DefaultSynchronize(Activity activity) noexcept;

    Timer (*advance)(u32) noexcept = &DefaultAdvance;
    Facing (*alternative)(Facing, std::span<const u8>, usize) noexcept = &DefaultAlternative;
    Facing (*rotate)(Facing) noexcept = &DefaultRotate;
    Step (*respond)(Contact) noexcept = &DefaultRespond;
    Update (*synchronize)(Activity) noexcept = &DefaultSynchronize;

    [[nodiscard]] bool Valid() const noexcept { return advance && alternative && rotate && respond && synchronize; }
};

} // namespace bof3
