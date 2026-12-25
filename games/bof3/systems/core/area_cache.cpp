#include <bof3/assets/schema/map_geometry.hpp>
#include <bof3/systems/core/area_cache.hpp>

namespace bof3::core {
namespace {

[[nodiscard]] usize ClipBytes(const BattleClip& clip) noexcept {
    usize total = clip.steps.size() * sizeof(BattleStep);
    for (const auto& frame : clip.frames) {
        total += frame.rgba.size();
    }
    return total;
}

[[nodiscard]] usize FieldMapByteCost(const FieldMap& area) noexcept {
    usize total = area.atlas.size() + area.geometry.size() * sizeof(MapQuad) + area.tiles.size() +
                  area.cell_codes.size() + area.tile_blend.size() + area.grid.size() * sizeof(u16) +
                  area.colors.size() * sizeof(u32) + area.cell_flags.size() * sizeof(CellFlags) +
                  area.corner_heights.size() * sizeof(std::array<f32, kQuadCornerCount>) +
                  area.lifted_corner_heights.size() * sizeof(std::array<f32, kQuadCornerCount>) +
                  area.cell_patches.size() * sizeof(CellPatch) + area.models.size() * sizeof(AreaModel) +
                  area.placements.size() * sizeof(Placement);
    for (const auto& list : area.setup_lists) {
        total += list.size();
    }
    for (const auto& anim : area.animations) {
        total += sizeof(TileAnimation) + anim.frames.size() * sizeof(std::pair<u32, u32>);
    }
    for (const auto& model : area.models) {
        total += model.quads.size() * sizeof(AreaModelQuad);
    }
    for (const auto& tex : area.model_textures) {
        total += tex.rgba.size();
    }
    for (const auto& p : area.placements) {
        total += p.waypoints.size() * sizeof(Vec2) + p.script_program.size() + p.image.rgba.size() +
                 p.opened.rgba.size() + ClipBytes(p.motion);
    }
    return total;
}

} // namespace

const FieldMap* AreaCache::Find(u32 area_index) const noexcept {
    return m_loaded.find(area_index);
}

const FieldMap* AreaCache::GetOrLoad(const GameContent& content, u32 area_index, Str* error) {
    if (auto* found = m_loaded.find(area_index)) return found;
    FieldMap area;
    if (!content.LoadArea(area_index, area, error)) return nullptr;
    const usize byte_cost = FieldMapByteCost(area);
    if (!m_loaded.Put(area_index, std::move(area), byte_cost)) return nullptr;
    return m_loaded.find(area_index);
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
