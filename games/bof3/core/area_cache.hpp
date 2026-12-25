#pragma once

// Retail-setup AreaCache: caches decoded FieldMaps by area index and resolves spawns
// directly from retail entrance/setup placements with zero spiral-search approximation.

#include <bof3/core/precision.hpp>
#include <bof3/schema/content.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>

namespace bof3::core {

using namespace ::core;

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
    ankerl::unordered_dense::map<u32, FieldMap> m_loaded;
};

} // namespace bof3::core
