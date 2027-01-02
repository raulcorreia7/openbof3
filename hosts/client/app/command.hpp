#pragma once

#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

namespace client {

using core::Str;
using core::u32;

enum class Shortcut : core::u8;
class InputActionMap;

struct Command {
    sim::InputSnapshot input;
    u32 frames = 1;
    Str capture;
    Str dev_command;
    Str editor_command;
    Shortcut shortcut{};
};

Command ParseCommand(const Str& line, const InputActionMap* bindings = nullptr);

} // namespace client
