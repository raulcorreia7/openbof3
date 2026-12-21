#include <bof3/scenario_variables.hpp>
#include <bof3/types.hpp>

#include "session_scenario_variables.h"

bof3::i32 session_script_equal(bof3::u32 slot, bof3::u8 current, bof3::u8 expected) {
    return session_scenario_variables().equal(slot, current, expected);
}

bof3::u8 session_script_assign(bof3::u32 slot, bof3::u8 current, bof3::u8 value) {
    return static_cast<bof3::u8>(session_scenario_variables().assign(slot, current, value));
}

bof3::u8 session_script_increment(bof3::u32 slot, bof3::u8 current) {
    return static_cast<bof3::u8>(session_scenario_variables().increment(slot, current));
}
