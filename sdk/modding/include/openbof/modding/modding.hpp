#pragma once

// Unified umbrella header for the OpenBOF3 modding facade.
// Pulls in portable prototype/package types, host archive loading,
// hook/trigger registries, the two-stage loader, and runtime helpers.

#include <openbof/modding/custom_area.hpp>
#include <openbof/modding/hook_registry.hpp>
#include <openbof/modding/mod_loader.hpp>
#include <openbof/modding/mod_runtime.hpp>
#include <openbof/modding/package.hpp>
#include <openbof/modding/package_host.hpp>
#include <openbof/modding/prototype_luau.hpp>
#include <openbof/modding/prototype_registry.hpp>
#include <openbof/modding/string_map.hpp>
#include <openbof/modding/trigger_registry.hpp>
#include <openbof/modding/validation.hpp>
