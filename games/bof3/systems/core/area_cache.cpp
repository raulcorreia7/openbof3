#include <bof3/systems/core/area_cache.hpp>
#include <bof3/assets/schema/map_geometry.hpp>

namespace bof3::core {

const FieldMap* AreaCache::Find(u32 area_index) const noexcept {
    const auto it = m_loaded.find(area_index);
    return it != m_loaded.end() ? &it->second : nullptr;
}

const FieldMap* AreaCache::GetOrLoad(const GameContent& content, u32 area_index, Str* error) {
    if (const auto* found = Find(area_index)) return found;
    FieldMap area;
    if (!content.LoadArea(area_index, area, error)) return nullptr;
    auto [it, _] = m_loaded.emplace(area_index, std::move(area));
    return &it->second;
}

void AreaCache::PrefetchNeighbors(const GameContent& content, u32 area_index, usize max_neighbors) {
    const auto* area = Find(area_index);
    if (area == nullptr || max_neighbors == 0u) return;
    usize prefetched = 0u;
    for (const auto& p : area->placements) {
        if (p.kind != PlacementKind::Warp || p.return_to_previous || prefetched >= max_neighbors) continue;
        if (Find(p.value) == nullptr && p.value < content.AreaCount()) {
            (void)GetOrLoad(content, p.value);
            ++prefetched;
        }
    }
}

AreaSpawnPoint AreaCache::ResolveRetailSpawn(const FieldMap& area, Opt<Vec2> explicit_spawn, usize entrance_index,
                                             PrecisionPolicy precision) noexcept {
    AreaSpawnPoint out{};
    if (explicit_spawn.has_value()) {
        out.xz = precision.QuantizeVec2(*explicit_spawn);
        out.from_explicit = true;
    } else {
        usize seen = 0u;
        const Placement* first_entrance = nullptr;
        const Placement* chosen = nullptr;
        for (const auto& p : area.placements) {
            if (p.kind != PlacementKind::Entrance) continue;
            if (first_entrance == nullptr) first_entrance = &p;
            if (seen == entrance_index) {
                chosen = &p;
                break;
            }
            ++seen;
        }
        if (chosen == nullptr) chosen = first_entrance;
        if (chosen != nullptr) {
            out.xz = precision.QuantizeVec2(chosen->position);
            out.direction = chosen->direction;
            out.from_entrance = true;
        } else {
            const Vec2 fallback{static_cast<f32>(area.width) * 0.5f, static_cast<f32>(area.height) * 0.5f};
            out.xz = precision.QuantizeVec2(fallback);
        }
    }
    const f32 sampled_h = SampleTerrainHeight(area.width, area.height, area.corner_heights, out.xz);
    out.height = precision.QuantizeCoord(sampled_h);
    return out;
}

} // namespace bof3::core
