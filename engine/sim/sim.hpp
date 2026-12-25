#pragma once

// Shallow umbrella header for sim public APIs and 1:1 subsystem namespaces.

#include <engine/sim/anim.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/connection_group.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/event_queue.hpp>
#include <engine/sim/events.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/hierarchy.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/mod_data.hpp>
#include <engine/sim/mod_options.hpp>
#include <engine/sim/mod_profile.hpp>
#include <engine/sim/nav.hpp>
#include <engine/sim/physics.hpp>
#include <engine/sim/prefab.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/relations.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/rng_modes.hpp>
#include <engine/sim/rule_pipeline.hpp>
#include <engine/sim/scaling_math.hpp>
#include <engine/sim/scheduler.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

namespace sim::world {
using sim::Name;
using sim::Parent;
using sim::PrefabRef;
using sim::PrevTransform;
using sim::SimWorld;
using sim::Teleported;
using sim::Transform;
using sim::WorldTransform;
} // namespace sim::world

namespace sim::physics {
using sim::Aabb;
using sim::CharacterBody;
using sim::Heightfield;
using sim::NavMesh;
using sim::NavMeshConfig;
using sim::PhysicsWorld;
using sim::RigidBodyDesc;
} // namespace sim::physics

namespace sim::script {
using sim::LuauHost;
using sim::LuauQuotas;
using sim::ModScriptSet;
using sim::PrototypeRecord;
} // namespace sim::script

namespace sim::snapshot {
using sim::AsyncSnapshotSaver;
using sim::LoadWorldBinary;
using sim::RewindBuffer;
using sim::SaveWorldBinary;
using sim::WorldSnapshotBinary;
} // namespace sim::snapshot

namespace sim::module {
using sim::GameHost;
using sim::HostBridge;
using sim::InputSnapshot;
using sim::LateInputLatch;
using sim::ModOptions;
using sim::RenderFrameOutput;
} // namespace sim::module
