#pragma once

// Unified `namespace core::memory` facade exposing engine arenas, heap box, and containers.
// Zero `using namespace` directives; clean per-symbol aliases only.

#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/arena_resource.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/memory/string_map.hpp>

namespace core::memory {

using core::BoundedLRUCache;
using core::DynamicBitset;
using core::HeapAlloc;
using core::HeapBox;
using core::HeapDeleter;
using core::HeapFree;
using core::MakeHeapBox;
using core::SmallVector;
using core::SPSCRingBuffer;
using core::StringMap;

inline void HeapPurge() noexcept {
    PurgeHeapMemory();
}

} // namespace core::memory
