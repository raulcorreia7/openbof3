#pragma once

// Public C++23 core contract header surface (sdk/core).
// Strictly flat C ABI at the EngineServices <-> GameModuleApi DLL seam (zero EnTT/STL across DLLs).

#include <engine/core/dynlib.hpp>
#include <engine/core/log.hpp>
#include <engine/core/memory_context.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/game_host.hpp>
#include <openbof3/sdk/core/contract.h>

namespace openbof3::sdk::core {

using ::EngineApi;
using ::EngineEventSubHandle;
using ::EngineGameGetApiFn;
using ::EngineGameModuleGetApiFn;
using ::EngineGameRestoreFn;
using ::EngineGameSnapshotEmitFn;
using ::EngineGameSnapshotFn;
using ::EngineGameSystemFn;
using ::EngineMemoryTelemetry;
using ::EnginePodEventFn;
using ::EngineServices;
using ::EngineStateView;
using ::EngineStateWriteFn;
using ::EngineStateWriter;
using ::GameApi;
using ::GameModuleApi;

using engine::core::apply_log_filter;
using engine::core::candidate_module_paths;
using engine::core::clear_channel_log_level;
using engine::core::effective_log_level;
using engine::core::format_module_filename;
using engine::core::get_channel_log_level;
using engine::core::get_log_level;
using engine::core::host_module_platform;
using engine::core::log_channel_name;
using engine::core::log_emit;
using engine::core::log_level_name;
using engine::core::LogChannel;
using engine::core::LogLevel;
using engine::core::LogRecord;
using engine::core::MemoryContext;
using engine::core::MemoryContextConfig;
using engine::core::MemoryTelemetry;
using engine::core::ModulePlatform;
using engine::core::parse_log_channel;
using engine::core::parse_log_level;
using engine::core::reset_log_levels;
using engine::core::resolve_module_path;
using engine::core::set_channel_log_level;
using engine::core::set_log_level;
using engine::core::set_structured_log_sink;
using engine::core::shared_lib_extension;
using engine::core::shared_lib_prefix;
using engine::core::should_log;
using engine::core::StructuredLogSink;

using engine::sim::EventBus;
using engine::sim::EventSubscription;
using engine::sim::FrameBeginEvent;
using engine::sim::FrameEndEvent;
using engine::sim::GameHost;
using engine::sim::GameModuleLoadedEvent;
using engine::sim::GameModuleUnloadingEvent;
using engine::sim::PodBoundaryEvent;
using engine::sim::SceneResetEvent;
using engine::sim::ScriptReloadedEvent;
using engine::sim::service_emit_pod;
using engine::sim::service_log;
using engine::sim::service_trigger_pod;

} // namespace openbof3::sdk::core
