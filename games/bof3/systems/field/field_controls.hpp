#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/field_actor_rules.hpp>
#include <bof3/systems/field/field_walk_rules.hpp>

namespace bof3 {

// One policy per world. Field movement consumes held directions at dispatch time,
// including during the separate camera script, which reads the unmodified pad.
struct FieldControls {
    enum Direction : u8 { Up = 1, Right = 2, Down = 4, Left = 8 };
    using Facing = WalkStep::Facing;
    enum class Pace : u8 { Keep, Walk, Run };

    struct Speed {
        bool poisoned{}, locked{}, walk_only{}, held{};
        u32 auto_run{};
    };

    struct Stride {
        u32 remaining{};
        bool end{}, animate{};
    };

    EncounterPacing encounters{};
    FieldRoutine routine{};
    FieldRequests requests{};
    PlacementRules placement{};
    WalkArrival arrival{};
    PartyJump jump{};
    PartyLadder ladder{};
    PartyModes party_modes{};
    CellWalk cell_walk{};
    PartyWalk party_walk{};
    ScriptWalk script_walk{};
    ActorSchedule schedule{};
    WalkCells cells{};
    WalkDispatch movement{};
    WalkStep walk{};
    WalkVelocity velocity{};
    WalkSteering steering{};
    u32 turn_ticks{2};
    FieldPath path{};
    WorldMapControls map{};
    FieldContact contact{};
    FieldForage forage{};
    ActorMotion motion{};
    ActorTurn turning{};
    BlockMotion blocks{};
    ActorEffects effects{};
    MovementStep step_motion{};
    RouteWait route_wait{};
    RockCollision rocks{};

    static u32 DefaultDirections(u32 keys, bool confused) noexcept;
    static Facing DefaultFace(u32 keys) noexcept;
    static Pace DefaultPace(Speed state) noexcept;
    static Stride DefaultStride(u32 ticks, bool running) noexcept;

    u32 (*directions)(u32, bool) noexcept = &DefaultDirections;
    Facing (*face)(u32 directions) noexcept = &DefaultFace;
    Pace (*pace)(Speed) noexcept = &DefaultPace;
    Stride (*stride)(u32, bool) noexcept = &DefaultStride;
    [[nodiscard]] bool NavigationValid() const noexcept {
        return requests.Valid() && placement.Valid() && routine.Valid() && walk.test && walk.advance &&
               velocity.Valid() && steering.Valid() && path.Valid() && arrival.Valid();
    }

    [[nodiscard]] bool WorldAndInteractionValid() const noexcept {
        return map.choose && map.camp && map.region && map.landmark && contact.Valid() && forage.Valid() &&
               encounters.Valid() && rocks.Valid() && cells.Valid();
    }

    [[nodiscard]] bool ActorRulesValid() const noexcept {
        return motion.Valid() && turning.Valid() && blocks.Valid() && effects.Valid() && step_motion.Valid() &&
               route_wait.Valid() && movement.dispatch && movement.damage && schedule.Valid();
    }

    [[nodiscard]] bool PartyAndHooksValid() const noexcept {
        return directions && face && pace && stride && jump.update && ladder.Valid() && party_modes.Valid() &&
               cell_walk.Valid() && party_walk.Valid() && script_walk.Valid();
    }

    [[nodiscard]] bool Valid() const noexcept {
        return NavigationValid() && WorldAndInteractionValid() && ActorRulesValid() && PartyAndHooksValid();
    }
};

} // namespace bof3
