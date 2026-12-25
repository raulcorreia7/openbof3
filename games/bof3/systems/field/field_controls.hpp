#pragma once

#include <bof3/systems/field/actor_motion.hpp>
#include <bof3/systems/field/actor_schedule.hpp>
#include <bof3/systems/field/actor_turn.hpp>
#include <bof3/systems/field/block_motion.hpp>
#include <bof3/systems/field/cell_walk.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/field/actor_effects_policy.hpp>
#include <bof3/systems/field/field_actor.hpp>
#include <bof3/systems/field/field_contact.hpp>
#include <bof3/systems/field/field_forage.hpp>
#include <bof3/systems/field/field_path.hpp>
#include <bof3/systems/field/field_requests.hpp>
#include <bof3/systems/field/movement_step.hpp>
#include <bof3/systems/party/ladder_policy.hpp>
#include <bof3/systems/party/party_modes_policy.hpp>
#include <bof3/systems/field/party_jump.hpp>
#include <bof3/systems/field/party_walk.hpp>
#include <bof3/systems/field/placement.hpp>
#include <bof3/systems/field/rock_collision.hpp>
#include <bof3/systems/field/route_wait.hpp>
#include <bof3/systems/field/script_walk.hpp>
#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/field/walk_arrival.hpp>
#include <bof3/assets/schema/walk_cells.hpp>
#include <bof3/systems/field/walk_dispatch.hpp>
#include <bof3/systems/field/walk_steering.hpp>
#include <bof3/systems/field/walk_step.hpp>
#include <bof3/systems/field/walk_velocity.hpp>
#include <bof3/systems/world/world_map_controls.hpp>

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

    u32 (*directions)(u32, bool) noexcept = [](u32 keys, bool confused) noexcept {
        if (!confused) return keys;
        return ((keys & (Up | Right)) << 2) | ((keys & (Down | Left)) >> 2);
    };

    Facing (*face)(u32 directions) noexcept = [](u32 keys) noexcept {
        switch (keys) {
        case Up:
            return Facing::NorthWest;
        case Up | Right:
            return Facing::North;
        case Right:
            return Facing::NorthEast;
        case Right | Down:
            return Facing::East;
        case Down:
            return Facing::SouthEast;
        case Down | Left:
            return Facing::South;
        case Left:
            return Facing::SouthWest;
        case Left | Up:
            return Facing::West;
        default:
            return Facing::None;
        }
    };

    Pace (*pace)(Speed) noexcept = [](Speed state) noexcept {
        if (state.poisoned) return Pace::Walk;
        if (state.locked) return Pace::Keep;
        // The save byte is compared to the held bit, even for noncanonical saves.
        return state.walk_only || state.auto_run == static_cast<u32>(state.held) ? Pace::Walk : Pace::Run;
    };

    // The last move consumes one tick. Arrival effects wait for the next dispatch.
    // The regular animation step still runs after the leader's mode handler.
    Stride (*stride)(u32, bool) noexcept = [](u32 ticks, bool running) noexcept {
        return Stride{ticks ? ticks - 1 : 0, ticks == 0, ticks && running};
    };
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
