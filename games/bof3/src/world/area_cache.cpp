#include "world/world_internal.hpp"

#include <array>
#include <cmath>
#include <utility>

namespace bof3 {
namespace detail {
namespace {

[[nodiscard]] Vec2 PickSpawn(const FieldMap& area) noexcept {
    for (const auto& p : area.placements) {
        if (p.kind == PlacementKind::Entrance) return p.position;
    }
    return {static_cast<f32>(area.width) * 0.5f, static_cast<f32>(area.height) * 0.5f};
}

} // namespace

void EnterFieldArea(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 area_index,
                    Opt<Vec2> explicit_spawn) {
    if (ctx.content == nullptr) return;
    Str err;
    const FieldMap* area = ctx.areas.GetOrLoad(*ctx.content, area_index, &err);
    if (area == nullptr) {
        ctx.session.status_banner = err;
        return;
    }
    auto& s = ctx.session;
    s.current_area_index = area_index;
    s.current_area_id = area->area_id;
    const Vec2 spawn = explicit_spawn ? *explicit_spawn : PickSpawn(*area);
    const f32 h = SampleTerrainHeight(area->width, area->height, area->corner_heights, spawn);
    s.player_position = {spawn.x, h, spawn.y};
    s.geometry_count = static_cast<u32>(area->geometry.size());
    s.model_count = std::max<u32>(1u, static_cast<u32>(area->models.size()));
    if (ctx.leader != entt::null && world.Registry().valid(ctx.leader)) {
        if (auto* tr = world.Registry().try_get<Transform3D>(ctx.leader)) tr->position = s.player_position;
        if (auto* trail = world.Registry().try_get<PartyTrail>(ctx.leader)) trail->Reset(s.player_position);
    }
    scr.field.ResetArea();
    scr.field.active_area_index = area_index;
    (void)SpawnAreaEntities(world, scr.field, *area, s.story, area_index);
    scr.orbit_camera.SnapCut(s.player_position);
    s.camera_cut_epoch = scr.orbit_camera.CutEpoch();
    s.camera_yaw_deg = static_cast<f32>(scr.orbit_camera.TargetYawDegrees());
    scr.scene_runner.NotifyAreaLoaded(area_index);
    world.EventsBus().Emit<AreaLoaded>(area_index, s.current_area_id);
    ctx.areas.PrefetchNeighbors(*ctx.content, area_index);
}

} // namespace detail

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

void AreaCache::PrefetchNeighbors(const GameContent& content, u32 area_index) {
    constexpr usize kMaxPrefetchNeighbors = 2u;
    const auto* area = Find(area_index);
    if (area == nullptr) return;
    usize prefetched = 0u;
    for (const auto& p : area->placements) {
        if (p.kind != PlacementKind::Warp || p.return_to_previous || prefetched >= kMaxPrefetchNeighbors) continue;
        if (Find(p.value) == nullptr && p.value < content.AreaCount()) {
            (void)GetOrLoad(content, p.value);
            ++prefetched;
        }
    }
}

} // namespace bof3
