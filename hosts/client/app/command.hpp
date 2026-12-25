#pragma once

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

namespace client {

using namespace core;
using core::Str;

struct Command {
    sim::InputSnapshot input;
    u32 frames = 1;
    Str capture;
    Str dev_command;
    Str editor_command;
};

Command ParseCommand(const Str& line);

} // namespace client
