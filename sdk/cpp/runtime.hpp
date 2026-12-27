#pragma once

// Public Engine SDK non-ECS runtime, SlotMap/ModBag/GameplayTag, event, rule, scheduler, and rewind vocabulary.

#include <engine/core/memory/gameplay_tags.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/rules/attribute_set.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/spatial_hash.hpp>

#include <sdk/types.hpp>

namespace sdk {

using core::memory::GameplayTag;
using core::memory::ModBag;
using core::memory::SlotHandle;
using core::memory::SlotMap;
using core::memory::TagSet;
using core::rules::AttributeSet;
using core::rules::DataPipeline;
using core::rules::PatchOperation;

using sim::ConnectionGroup;
using sim::EventBus;
using sim::EventQueue;
using sim::EventSubscription;
using sim::HostBridge;
using sim::ModSaveStore;
using sim::PhaseScheduler;
using sim::RewindBuffer;
using sim::RewindConfig;
using sim::RulePipeline;
using sim::RulePipelineRegistry;
using sim::RuleStage;
using sim::SimPhase;
using sim::SimRuntime;
using sim::SpatialHashGrid;
using sim::SpatialRayHit;
using sim::SystemFn;
using sim::WrapSystemFn;

} // namespace sdk
