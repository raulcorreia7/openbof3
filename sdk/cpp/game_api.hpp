#pragma once

// OpenBOF3 C++23 SDK contract header for game modules.
//
// C/C++ game modules implement the flat versioned C11 contract
// (`openbof::GameModuleContract` <-> `openbof::HostServiceTable`) exported via
// `engine_game_module_get_api` in `<openbof/contract.hpp>`. No EntityStore, STL, or
// RTTI types cross the module boundary.

#include <engine/sim/game_host.hpp>
#include <openbof/contract.hpp>
#include <openbof/sdk/ecs.hpp>

namespace openbof {

using sim::GameHost;

} // namespace openbof
