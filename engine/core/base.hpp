#pragma once

// Shallow umbrella header for engine::base public APIs.

#include <engine/core/achievements.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/audio_clip.hpp>
#include <engine/core/audio_synth.h>
#include <engine/core/clock.hpp>
#include <engine/core/crash_report.hpp>
#include <engine/core/dynlib.hpp>
#include <engine/core/fn_view.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/io/async_vfs.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/log.hpp>
#include <engine/core/math.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/core/memory/slot_pool.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/memory/tlsf_pool.hpp>
#include <engine/core/menu_edit.hpp>
#include <engine/core/perf_config.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
