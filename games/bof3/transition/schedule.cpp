#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "actor_commands.h"
#include "session_field.h"
#include "session_schedule.h"

#include <algorithm>
#include <limits>

using bof3::i16;
using bof3::i8;

namespace {
using Rules = bof3::ActorSchedule;

// Only this adapter knows packed command widths and branch addressing.
// Read from the calling actor, never the global last-dispatched script.
struct Stream {
    ActorRoute* route{};
    bof3::i32 width{1};

    [[nodiscard]] bof3::u32 byte(bof3::u32 offset = 0) const { return route->stream[*route->cursor + offset]; }
    [[nodiscard]] bof3::u32 word(bof3::u32 offset) const { return (byte(offset) << 8) | byte(offset + 1); }
    [[nodiscard]] bof3::u32 remaining() const { return *route->count; }
    void repeat(bof3::u32 count) const { *route->count = static_cast<bof3::u8>(count); }
    void shift(bof3::i32 offset) const { *route->cursor = static_cast<bof3::u16>(*route->cursor + offset); }
    void finish() const { shift(width); }
    [[nodiscard]] bof3::u32 record_width(const bof3::u8* record) const {
        switch (*record) {
        case ACTOR_SCRIPT_MOTION_SET_ACTOR_MODE:
            return record[1] == route->attach_mode ? 5 : 2;
        case ACTOR_SCRIPT_FLOW_RUN_SCRIPT:
        case ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT:
            return (record[3] & ACTOR_SCRIPT_RUN_BEGIN) != 0 ? 5 : 4;
        default:
            return route->lengths[*record];
        }
    }
    void seek(bof3::u32 address) const {
        *route->cursor = static_cast<bof3::u16>(address);
        if (!(address & ACTOR_SCRIPT_LABEL_FLAG)) return;

        // Retail label addresses always search from the start, even for backward branches.
        const auto label = static_cast<bof3::u8>(address);
        bof3::u16 offset = 0;
        for (;;) {
            const auto* record = route->stream + offset;
            if (*record == ACTOR_SCRIPT_FLOW_SKIP && record[1] == label) {
                *route->cursor = offset;
                return;
            }
            offset = static_cast<bof3::u16>(offset + record_width(record));
        }
    }
    [[nodiscard]] bof3::i32 modify() const {
        const bof3::i32 operands = route_variable(route);
        return operands < 0 ? operands : operands + 1;
    }
    [[nodiscard]] bof3::u32 perform(bof3::u32 facing) const { return route_effect(route, facing); }
    void wait(bof3::u32 ticks) const {
        route_wait(route, std::min<bof3::u32>(ticks, std::numeric_limits<bof3::u8>::max()));
    }
    void walk(Rules::Walk action) const { route_walk(route, action.facing, action.steps); }

    void turn(Rules::Turn action) const { route_turn(route, action.x, action.y, action.z, action.frames); }
    void play(const Rules::Cue& action) const { route_play(action.id, action.range); }

    [[nodiscard]] bof3::u32 direction() const { return route_direction(route); }
    void orient(bof3::u32 direction) const { route_orient(route, direction); }
    [[nodiscard]] bof3::u32 select(bof3::u32 script) const { return route_select(route, script); }
    void spawn(Rules::Spawn action) const {
        if (action.origin == Rules::Spawn::Origin::Screen)
            route_claim(route, action.kind, action.velocity, action.selection);
        else
            route_spawn(route, action.kind, action.velocity, action.selection);
    }

    [[nodiscard]] Rules::Instruction read() {
        const auto opcode = byte();
        route->opcode = static_cast<bof3::u8>(opcode);
        width = 1;
        switch (opcode) {
        case ACTOR_SCRIPT_FLOW_JUMP:
            if ((byte(1) & ACTOR_SCRIPT_TARGET_HI_MASK) == ACTOR_SCRIPT_TARGET_HI_LABEL) return Rules::Seek{word(1)};
            return Rules::Jump{static_cast<bof3::i32>(word(1))};
        case ACTOR_SCRIPT_FLOW_LOOP:
            width = 3;
            return Rules::Loop{static_cast<i8>(byte(1)), byte(2)};
        case ACTOR_SCRIPT_FLOW_CALL_AREA_SCRIPT:
        case ACTOR_SCRIPT_FLOW_SHOW_BATTLERS:
            width = 2;
            return Rules::Effect{};
        case ACTOR_SCRIPT_FLOW_SKIP:
            return Rules::Jump{2};
        case ACTOR_SCRIPT_FLOW_END:
            return Rules::Seek{0};
        case ACTOR_SCRIPT_FLOW_SET_POSITION:
            width = 5;
            return Rules::Effect{};
        case ACTOR_SCRIPT_FLOW_RUN_SCRIPT:
        case ACTOR_SCRIPT_FLOW_RUN_TALK_SCRIPT:
            width = static_cast<bof3::i32>(record_width(route->stream + *route->cursor));
            return Rules::Effect{};
        default:
            if (opcode >= ACTOR_SCRIPT_FLOW_IF_VAR_EQUALS && opcode <= ACTOR_SCRIPT_FLOW_IF_VARS_MASK) {
                const auto test = static_cast<Rules::Condition>((opcode - ACTOR_SCRIPT_FLOW_IF_VAR_EQUALS) / 2);
                const bof3::i32 reference = (opcode & 1) ? route_value(byte(1)) : static_cast<bof3::i32>(byte(1));
                const bof3::i32 value = route_value(byte(2));
                return Rules::Branch{test, value, reference, word(3), word(5)};
            }
            if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_VAR) return Rules::Variable{};
            if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_SOUND) return Rules::Effect{};
            return Rules::Paced{};
        }
    }

    [[nodiscard]] Rules::Face face() const {
        const auto opcode = byte();
        if (opcode == ACTOR_SCRIPT_FACE_AXIS_BASE_34) return {0x34, true};
        if (opcode == ACTOR_SCRIPT_FACE_AXIS_BASE_10) return {0x10, true};
        if (opcode >= ACTOR_SCRIPT_FACE_SELECT_BASE_14 && opcode <= ACTOR_SCRIPT_FACE_SELECT_BASE_2C)
            return {0x14 + 8 * (opcode - ACTOR_SCRIPT_FACE_SELECT_BASE_14), false};
        return {0, false};
    }

    [[nodiscard]] Rules::Action helper() {
        const auto opcode = byte();
        if (opcode == ACTOR_SCRIPT_SPAWN_WAIT_ALIVE)
            return Rules::Wait{Rules::Gate::Helper, route_helper_active(route) != 0};
        const bool screen = opcode < ACTOR_SCRIPT_SPAWN_AT_ACTOR_FIRST;
        const auto kind =
            opcode - (screen ? ACTOR_SCRIPT_SPAWN_CLAIM_AT_SCREEN_FIRST : ACTOR_SCRIPT_SPAWN_AT_ACTOR_FIRST);
        if (kind >= 6) return Rules::Effect{};
        width = 3;
        return Rules::Spawn{screen ? Rules::Spawn::Origin::Screen : Rules::Spawn::Origin::Actor, kind,
                            static_cast<i8>(byte(1)), static_cast<i8>(byte(2))};
    }

    [[nodiscard]] Rules::Action issue() {
        route->opcode = static_cast<bof3::u8>(byte());
        width = 1;
        if (route_hook(route)) return Rules::Hold{};
        // A hook can move the cursor. Dispatch the original group but read
        // operands (including the specific wait opcode) from the new location.
        const bof3::u32 opcode = route->opcode;
        if (opcode >= ACTOR_SCRIPT_GROUP_WALK_FACING_0_1 && opcode < ACTOR_SCRIPT_GROUP_SET_ROUTE_WAIT)
            return Rules::Walk{static_cast<bof3::u8>(byte() - ACTOR_SCRIPT_GROUP_WALK_FACING_0_1) / 8u, byte() & 7};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_SET_ROUTE_WAIT) return Rules::Delay{opcode & 15};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_FACE) return face();
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_SPAWN) return helper();
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_VAR) return Rules::Hold{};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_WAIT) {
            switch (byte()) {
            case ACTOR_SCRIPT_WAIT_SET_PARTY_SLOT_MOVE:
                // The native ramp stores the frame byte as signed before dividing.
                width = 8;
                return Rules::Turn{static_cast<i16>(word(1)), static_cast<i16>(word(3)), static_cast<i16>(word(5)),
                                   static_cast<i8>(byte(7))};
            case ACTOR_SCRIPT_WAIT_PLAY_CUE_ON_SCRIPT: {
                width = 5;
                Rules::Cue cue{};
                if (route_cue_frame(route, &cue.current, &cue.previous)) {
                    cue.id = word(1);
                    cue.range = byte(4);
                    cue.trigger = byte(3);
                }
                return cue;
            }
            case ACTOR_SCRIPT_WAIT_CALL_AREA_SCRIPT:
            case ACTOR_SCRIPT_WAIT_SET_UNK_06:
                width = 2;
                return Rules::Effect{};
            case ACTOR_SCRIPT_WAIT_WAIT_PARTY_SLOT_MOVE:
                return Rules::Wait{Rules::Gate::Turn, route_busy(route) != 0};
            case ACTOR_SCRIPT_WAIT_WAIT_MESSAGE:
                return Rules::Wait{Rules::Gate::Message, route_busy(route) != 0};
            case ACTOR_SCRIPT_WAIT_WAIT_WINDOW_EFFECT:
                return Rules::Wait{Rules::Gate::Window, route_busy(route) != 0};
            case ACTOR_SCRIPT_WAIT_WAIT_BATTLE:
                return Rules::Wait{Rules::Gate::Battle, route_busy(route) != 0};
            default:
                break;
            }
        }
        return Rules::Effect{};
    }
};
} // namespace

bof3::u32 actor_schedule_run(ActorRoute* route, bof3::u32 facing) {
    const auto schedule = session_field_controls().schedule;
    Stream stream{route};
    return schedule.run(stream, facing);
}
