#pragma once

// Retail-setup AreaCache: caches decoded FieldMaps by area index in a bounded core::BoundedLRUCache
// and resolves spawns directly from retail entrance/setup placements with zero spiral-search approximation.

#include <bof3/assets/schema/content.hpp>
#include <bof3/systems/core/precision.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace bof3::core {

using ::core::f32;
using ::core::Opt;
using ::core::Str;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;

struct AreaSpawnPoint {
    Vec2 xz{0.0f, 0.0f};
    f32 height = 0.0f;
    u8 direction = 0u;
    bool from_explicit = false;
    bool from_entrance = false;
};

class AreaCache {
public:
    static constexpr usize kDefaultPrefetchNeighbors = 2u;
#if defined(__EMSCRIPTEN__)
    static constexpr bool kConstrainedMemory = true;
#else
    static constexpr bool kConstrainedMemory = (sizeof(void*) == 4u);
#endif
    static constexpr usize kDefaultMaxAreas = kConstrainedMemory ? 8u : 32u;
    static constexpr usize kDefaultMaxBytes = (kConstrainedMemory ? usize{16} : usize{128}) * 1024u * 1024u;

    explicit AreaCache(usize max_areas = kDefaultMaxAreas, usize max_bytes = kDefaultMaxBytes)
        : m_loaded(max_areas, max_bytes) {}

    [[nodiscard]] const FieldMap* Find(u32 area_index) const noexcept;
    [[nodiscard]] const FieldMap* GetOrLoad(const GameContent& content, u32 area_index, Str* error = nullptr);
    void PrefetchNeighbors(const GameContent& content, u32 area_index, usize max_neighbors = kDefaultPrefetchNeighbors);
    void Clear() noexcept { m_loaded.clear(); }
    [[nodiscard]] usize LoadedCount() const noexcept { return m_loaded.size(); }

    // Resolves spawn position strictly from explicit override or retail PlacementKind::Entrance
    // (no 16-tile spiral approximation), quantized through the active PrecisionPolicy.
    [[nodiscard]] static AreaSpawnPoint ResolveRetailSpawn(const FieldMap& area, Opt<Vec2> explicit_spawn = {},
                                                           usize entrance_index = 0u,
                                                           PrecisionPolicy precision = {}) noexcept;

private:
    mutable ::core::BoundedLRUCache<u32, FieldMap> m_loaded;
};

} // namespace bof3::core
