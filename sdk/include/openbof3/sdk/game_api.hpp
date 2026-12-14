#pragma once

// OpenBOF3 C++23 typed helpers for game modules implementing GameApiV1.

#include <engine/sim/game_host.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.h>

namespace openbof3::sdk {

using ::EngineApiV1;
using ::EngineGameGetApiFn;
using ::EngineGameRestoreFn;
using ::EngineGameSnapshotEmitFn;
using ::EngineGameSnapshotFn;
using ::EngineGameSystemFn;
using ::GameApiV1;

using engine::sim::bind_game_meta_context;
using engine::sim::GameHost;
using engine::sim::register_game_component;
using engine::sim::register_game_system;
using engine::sim::track_game_connection;

} // namespace openbof3::sdk
