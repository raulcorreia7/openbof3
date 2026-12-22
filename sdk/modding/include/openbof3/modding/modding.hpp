#pragma once

// Unified umbrella header for the OpenBOF3 modding facade.
// Pulls in portable prototype/package types, host archive loading,
// hook/trigger registries, the two-stage loader, and runtime helpers.

#include <openbof3/modding/custom_area.hpp>
#include <openbof3/modding/hook_registry.hpp>
#include <openbof3/modding/mod_loader.hpp>
#include <openbof3/modding/mod_runtime.hpp>
#include <openbof3/modding/package.hpp>
#include <openbof3/modding/package_host.hpp>
#include <openbof3/modding/prototype_luau.hpp>
#include <openbof3/modding/prototype_registry.hpp>
#include <openbof3/modding/string_map.hpp>
#include <openbof3/modding/trigger_registry.hpp>
#include <openbof3/modding/validation.hpp>
