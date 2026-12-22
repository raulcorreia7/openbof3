#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>

namespace engine::client::app {

using namespace engine::types;
using engine::core::Str;

struct Command {
    sim::InputSnapshot input;
    u32 frames = 1;
    Str capture;
    Str dev_command;
};

Command parse_command(const Str& line);

} // namespace engine::client::app
