#pragma once

// Unified `namespace core::memory` facade exposing engine arenas, pools, heap box, and containers.
// Zero `using namespace` directives; clean per-symbol aliases only.

#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/fixed_vector.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/core/memory/ring_buffer.hpp>
#include <engine/core/memory/slot_pool.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/memory/tlsf_pool.hpp>

namespace core::memory {

using core::AcquireScratch;
using core::AreaArena;
using core::ArenaMark;
using core::BasicArena;
using core::BoundedLRUCache;
using core::DynamicBitset;
using core::FixedVector;
using core::FrameArena;
using core::HeapAlloc;
using core::HeapBox;
using core::HeapDeleter;
using core::HeapFree;
using core::MakeHeapBox;
using core::MemoryContext;
using core::MemTag;
using core::RingBuffer;
using core::ScratchGuard;
using core::SlotPool;
using core::SmallVector;
using core::SPSCRingBuffer;
using core::StringMap;
using core::TLSFPool;
using core::VirtualArena;

inline void HeapPurge() noexcept {
    core::PurgeHeapMemory();
}

} // namespace core::memory
