#pragma once

// OpenBOF3 C++23 SDK contract header for game modules.
//
// Primary external ABI (C11, ABI-isolated):
//   New and external C/C++ game modules MUST implement the flat versioned C11
//   contract (`GameModuleApi` <-> `EngineServices`) exported via
//   `engine_game_module_get_api` in `<openbof3/sdk/game_api.h>`.
//   No EnTT, STL, or RTTI types cross the `GameModuleApi` boundary; hosts
//   auto-negotiate `engine_game_module_get_api` ahead of any legacy symbol.
//
// Legacy shared-registry ABI (deprecated):
//   `GameApi` / `EngineApi` and the shared-registry C++ helpers below are
//   deprecated and retained solely for backward compatibility with existing
//   in-tree modules that require matching C++23/EnTT layouts on both sides.
//   Do not use them for new external modules.

#include <engine/sim/game_host.hpp>
#include <openbof3/sdk/ecs.hpp>
#include <openbof3/sdk/game_api.h>

namespace openbof3::sdk {

// Primary external C11 ABI contract (preferred for all new modules).
using ::EngineGameModuleGetApiFn;
using ::EngineServices;
using ::EngineStateView;
using ::EngineStateWriteFn;
using ::EngineStateWriter;
using ::GameModuleApi;

// @deprecated Legacy shared-registry ABI retained for backward compatibility.
// Prefer `GameModuleApi` / `EngineServices` via `engine_game_module_get_api`.
using ::EngineApi;
// @deprecated Legacy shared-registry entry-point signature; use `EngineGameModuleGetApiFn`.
using ::EngineGameGetApiFn;
// @deprecated Legacy shared-registry snapshot restore callback.
using ::EngineGameRestoreFn;
// @deprecated Legacy shared-registry snapshot emit callback.
using ::EngineGameSnapshotEmitFn;
// @deprecated Legacy shared-registry snapshot callback.
using ::EngineGameSnapshotFn;
// @deprecated Legacy shared-registry system callback.
using ::EngineGameSystemFn;
// @deprecated Legacy shared-registry game descriptor; implement `GameModuleApi` instead.
using ::GameApi;

using engine::sim::GameHost;

// @deprecated Legacy EngineApi helper; retained as a no-op for existing `GameApi` modules.
using engine::sim::bind_game_meta_context;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using engine::sim::register_game_component;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using engine::sim::register_game_system;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using engine::sim::track_game_connection;

} // namespace openbof3::sdk
