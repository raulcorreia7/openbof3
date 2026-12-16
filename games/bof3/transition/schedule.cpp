#include <bof3/field_controls.hpp>

#include "actor_commands.h"
#include "session_field.h"
#include "session_schedule.h"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace {
using Rules = bof3::ActorSchedule;

// Only this adapter knows packed command widths and branch addressing.
// Read from the calling actor, never the global last-dispatched script.
struct Stream {
    ActorRoute* route;
    int width{1};

    [[nodiscard]] unsigned byte(unsigned offset = 0) const { return route->stream[*route->cursor + offset]; }
    [[nodiscard]] unsigned word(unsigned offset) const { return (byte(offset) << 8) | byte(offset + 1); }
    [[nodiscard]] unsigned remaining() const { return *route->count; }
    void repeat(unsigned count) const { *route->count = static_cast<unsigned char>(count); }
    void shift(int offset) const { *route->cursor = static_cast<unsigned short>(*route->cursor + offset); }
    void finish() const { shift(width); }
    void seek(unsigned address) const {
        *route->cursor = static_cast<unsigned short>(address);
        if (address & ACTOR_SCRIPT_LABEL_FLAG) route_resolve(route);
    }
    [[nodiscard]] int modify() const {
        const int operands = route_variable(route);
        return operands < 0 ? operands : operands + 1;
    }
    [[nodiscard]] unsigned perform(unsigned facing) const { return route_effect(route, facing); }
    void wait(unsigned ticks) const {
        route_wait(route, std::min<unsigned>(ticks, std::numeric_limits<unsigned char>::max()));
    }
    void walk(Rules::Walk action) const { route_walk(route, action.facing, action.steps); }

    [[nodiscard]] Rules::Instruction read() {
        const auto opcode = byte();
        route->opcode = static_cast<unsigned char>(opcode);
        width = 1;
        switch (opcode) {
        case ACTOR_SCRIPT_FLOW_JUMP:
            if ((byte(1) & ACTOR_SCRIPT_TARGET_HI_MASK) == ACTOR_SCRIPT_TARGET_HI_LABEL) return Rules::Seek{word(1)};
            return Rules::Jump{static_cast<int>(word(1))};
        case ACTOR_SCRIPT_FLOW_LOOP:
            width = 3;
            return Rules::Loop{static_cast<std::int8_t>(byte(1)), byte(2)};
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
            width = (byte(3) & ACTOR_SCRIPT_RUN_BEGIN) != 0 ? 5 : 4;
            return Rules::Effect{};
        default:
            if (opcode >= ACTOR_SCRIPT_FLOW_IF_VAR_EQUALS && opcode <= ACTOR_SCRIPT_FLOW_IF_VARS_MASK) {
                const auto test = static_cast<Rules::Condition>((opcode - ACTOR_SCRIPT_FLOW_IF_VAR_EQUALS) / 2);
                const int reference = (opcode & 1) ? route_value(byte(1)) : static_cast<int>(byte(1));
                const int value = route_value(byte(2));
                return Rules::Branch{test, value, reference, word(3), word(5)};
            }
            if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_VAR) return Rules::Variable{};
            if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_SOUND) return Rules::Effect{};
            return Rules::Paced{};
        }
    }

    [[nodiscard]] Rules::Action issue() {
        route->opcode = static_cast<unsigned char>(byte());
        width = 1;
        if (route_hook(route)) return Rules::Hold{};
        // A hook can move the cursor. Dispatch the original group but read
        // operands (including the specific wait opcode) from the new location.
        const unsigned opcode = route->opcode;
        if (opcode >= ACTOR_SCRIPT_GROUP_WALK_FACING_0_1 && opcode < ACTOR_SCRIPT_GROUP_SET_ROUTE_WAIT)
            return Rules::Walk{static_cast<unsigned char>(byte() - ACTOR_SCRIPT_GROUP_WALK_FACING_0_1) / 8u,
                               byte() & 7};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_SET_ROUTE_WAIT) return Rules::Delay{opcode & 15};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_VAR) return Rules::Hold{};
        if ((opcode & ACTOR_SCRIPT_GROUP_MASK) == ACTOR_SCRIPT_GROUP_WAIT) {
            switch (byte()) {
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

unsigned actor_schedule_run(ActorRoute* route, unsigned facing) {
    const auto schedule = session_field_controls().schedule;
    Stream stream{route};
    return schedule.run(stream, facing);
}
