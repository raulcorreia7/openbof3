#pragma once

// Umbrella header for the unified Factorio-grade two-stage engine/modding runtime.

#include <modding/control_stage.hpp>
#include <modding/pack_planner.hpp>
#include <modding/prototype_store.hpp>
#include <modding/settings_stage.hpp>

namespace modding::pack {
using modding::MountedPackInfo;
using modding::PackPlanner;
} // namespace modding::pack

namespace modding::data {
using modding::PrototypeStore;
} // namespace modding::data

namespace modding::runtime {
using modding::ControlStage;
using modding::EventFilter;
using modding::EventValue;
using modding::FrozenSettings;
using modding::MigrationReport;
using modding::SettingsStage;
} // namespace modding::runtime
