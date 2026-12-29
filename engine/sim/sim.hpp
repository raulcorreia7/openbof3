#pragma once

// Shallow umbrella header for sim public APIs and 1:1 subsystem namespaces.

#include <engine/sim/anim.hpp>
#include <engine/sim/connection_group.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/event_queue.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/late_input_latch.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/rule_pipeline.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/save_schema.hpp>
#include <engine/sim/scaling_math.hpp>
#include <engine/sim/scheduler.hpp>
#include <engine/sim/spatial_hash.hpp>

namespace sim::physics {
using sim::Aabb;
using sim::CharacterBody;
using sim::Heightfield;
using sim::PhysicsWorld;
using sim::RigidBodyDesc;
using sim::SpatialHashGrid;
} // namespace sim::physics

namespace sim::script {
using sim::LuauHost;
using sim::LuauQuotas;
using sim::ModScriptSet;
using sim::PrototypeRecord;
} // namespace sim::script

namespace sim::module {
using sim::GameHost;
using sim::HostBridge;
using sim::InputSnapshot;
using sim::LateInputLatch;
using sim::ModOptions;
using sim::RenderFrameOutput;
} // namespace sim::module
