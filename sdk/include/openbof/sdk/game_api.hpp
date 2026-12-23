#pragma once

// OpenBOF3 C++23 SDK contract header for game modules.
//
// Primary external ABI (C11, ABI-isolated):
//   New and external C/C++ game modules MUST implement the flat versioned C11
//   contract (`openbof::GameModuleContract` <-> `openbof::HostServiceTable`)
//   exported via `engine_game_module_get_api` in `<openbof/contract.hpp>`.
//   No EnTT, STL, or RTTI types cross the module boundary; hosts auto-negotiate
//   `engine_game_module_get_api` ahead of any legacy symbol.
//
// Legacy shared-registry ABI (deprecated):
//   `GameApi` / `EngineApi` and the shared-registry C++ helpers below are
//   deprecated and retained solely for backward compatibility with existing
//   in-tree modules that require matching C++23/EnTT layouts on both sides.
//   Do not use them for new external modules.

#include <engine/sim/game_host.hpp>
#include <openbof/contract.hpp>
#include <openbof/sdk/ecs.hpp>

namespace openbof {

// @deprecated Legacy shared-registry ABI retained for backward compatibility.
// Prefer `GameModuleContract` / `HostServiceTable` via `engine_game_module_get_api`.
using ::EngineApi;
// @deprecated Legacy shared-registry entry-point signature; use `GameModuleEntryFn`.
using ::EngineGameGetApiFn;
// @deprecated Legacy shared-registry snapshot restore callback.
using ::EngineGameRestoreFn;
// @deprecated Legacy shared-registry snapshot emit callback.
using ::EngineGameSnapshotEmitFn;
// @deprecated Legacy shared-registry snapshot callback.
using ::EngineGameSnapshotFn;
// @deprecated Legacy shared-registry system callback.
using ::EngineGameSystemFn;
// @deprecated Legacy shared-registry game descriptor; implement `GameModuleContract` instead.
using ::GameApi;

using sim::GameHost;

// @deprecated Legacy EngineApi helper; retained as a no-op for existing `GameApi` modules.
using sim::BindGameMetaContext;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::RegisterGameComponent;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::RegisterGameSystem;
// @deprecated Legacy EngineApi helper for shared-registry `GameApi` modules.
using sim::TrackGameConnection;

} // namespace openbof
