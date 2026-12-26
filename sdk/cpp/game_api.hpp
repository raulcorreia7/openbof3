#pragma once

// Engine C++23 SDK contract header for game modules.
//
// C/C++ game modules implement the flat versioned C11 contract
// (`sdk::GameModuleContract` <-> `sdk::HostServiceTable`) exported via
// `engine_game_module_get_api` in `<sdk/contract.hpp>`. No EntityStore, STL, or
// RTTI types cross the module boundary.

#include <engine/sim/game_host.hpp>

#include <sdk/contract.hpp>
#include <sdk/ecs.hpp>

namespace sdk {

using sim::GameHost;

} // namespace sdk
