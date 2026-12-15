#include "world_map.hpp"

#include "draw.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <format>

namespace bof3 {
namespace {
using Region = WorldMapContent::Region;
using Landmark = WorldMapContent::Landmark;
using engine::sim::HostBridge;

const Region* region_of(const WorldMapContent& map, usize destination, usize selected) {
    for (const auto& region : map.regions)
        if (selected == region.area) return &region;
    for (const auto& region : map.regions)
        if (region.area == destination) return &region;
    for (const auto& region : map.regions)
        if (std::ranges::any_of(region.landmarks,
                                [&](const Landmark& mark) { return !mark.spot && mark.area == destination; }))
            return &region;
    return nullptr;
}

void guide_text(RenderFrameOutput& frame, StrView text, Vec2 start, f32 scale) {
    while (!text.empty()) {
        const auto end = text.find_first_of("\n\f");
        label(frame, start.x, start.y, .025f * scale, text.substr(0, end));
        if (end == StrView::npos) break;
        text.remove_prefix(end + 1);
        start.y += .036f * scale;
    }
}

void markers(HostBridge& host, const Region& region, const FieldMap& grid, usize destination, Vec2 origin, Vec2 size,
             f32 aspect, f32 scale, usize spot) {
    for (const auto& landmark : region.landmarks) {
        // Use the first actual portal into each location. A guide record alone
        // does not imply a known position on this terrain.
        const auto warp = std::ranges::find_if(grid.placements, [&](const Placement& p) {
            return p.kind == PlacementKind::Warp && !p.return_to_previous && p.value == landmark.area;
        });
        if (!landmark.spot && warp == grid.placements.end()) continue;
        const auto location = landmark.spot ? landmark.position : warp->position;
        const Vec2 pos = origin + size * location / Vec2{grid.width, grid.height};
        if (landmark.area == destination && landmark.spot == spot) {
            draw_cursor(host, pos.x - .069f * scale / aspect, pos.y - .015f * scale, .036f * scale, 16);
            draw_actor(host.frame, pos, .075f * scale, aspect, 0, true, 17);
        } else
            draw_sprite(host.frame, region.marker, pos, .033f * scale, aspect, true, 14);
    }
}
} // namespace

bool world_map_is_fairy_village(usize destination, usize selected) noexcept {
    return selected != 0u && destination >= 175u && destination <= 185u;
}

usize world_map_step(const GameContent& content, usize destination, u32 keys, usize& selected, usize& spot) {
    using namespace engine::sim;
    const auto& map = content.world_map;
    if (keys & (HostInputUp | HostInputDown)) {
        selected = 0;
        spot = 0;
    }
    if (map.regions.empty() || !(keys & (HostInputLeft | HostInputRight | HostInputPrevious | HostInputNext)))
        return destination;
    const auto* current = region_of(map, destination, selected);
    if (!current) return map.regions.front().area;
    if (keys & (HostInputNext | HostInputPrevious)) {
        const auto index = static_cast<usize>(current - map.regions.data());
        const auto count = map.regions.size();
        selected = map.regions[(index + ((keys & HostInputNext) ? 1 : count - 1)) % count].area;
        spot = 0;
        return selected;
    }
    selected = current->area;
    const auto& rows = current->landmarks;
    const auto it =
        std::ranges::find_if(rows, [&](const Landmark& mark) { return mark.area == destination && mark.spot == spot; });
    const auto index = static_cast<usize>(it - rows.begin());
    const auto next = (index + ((keys & HostInputRight) ? 1 : rows.size())) % (rows.size() + 1);
    spot = next == rows.size() ? 0 : rows[next].spot;
    return next == rows.size() ? selected : rows[next].area;
}

void draw_world_map(HostBridge& host, const GameContent& content, usize destination, f32 scale, u32 chapter,
                    usize selected, usize spot, Span<const FieldMap> mod_areas) {
    auto& frame = host.frame;
    frame.active_mode = "WorldMap";
    frame.counters.emplace_back("destination", destination);
    const auto* region = region_of(content.world_map, destination, selected);
    const auto index = region ? region->area : destination;
    const auto aspect = static_cast<f32>(host.width) / static_cast<f32>(host.height);
    const bool stacked = aspect < 1.17f;
    if (stacked) scale = std::min(scale, .52f);
    const Vec2 center = stacked ? Vec2{.5f, .32f} : Vec2{.336f, .492f};
    const Vec2 panel = stacked ? Vec2{.04f, .605f} : Vec2{.642f, .13f};
    const Vec2 extent = stacked ? Vec2{.92f, .355f} : Vec2{.33f, .73f};
    const Vec2 text = panel + Vec2{.025f, .045f * scale};
    frame.clear_color = {.04f, .06f, .085f, 1};
    draw_window(host, panel.x, panel.y, extent.x, extent.y);
    label(frame, text.x, text.y, .033f * scale, "World Map", {1, .84f, .52f, 1});
    label(frame, text.x, panel.y + extent.y - .151f * scale, .022f * scale, "F/H Camp   ? Encounter",
          {.56f, .92f, .82f, 1});
    label(frame, text.x, panel.y + extent.y - .113f * scale, .022f * scale, "↑ ↓ Area   ← → Landmark");
    label(frame, text.x, panel.y + extent.y - .071f * scale, .022f * scale, "Q/E Region  Enter Go  Esc Back");
    if (index >= content.areas.size() || destination >= content.areas.size()) {
        if (destination > content.areas.size()) {
            const usize mod_idx = destination - content.areas.size() - 1u;
            if (mod_idx < mod_areas.size()) {
                const auto& custom = mod_areas[mod_idx];
                label(frame, text.x, text.y + .084f * scale, .029f * scale,
                      custom.display_name.empty() ? StrView{custom.area_id} : StrView{custom.display_name});
                label(frame, text.x, text.y + .132f * scale, .025f * scale,
                      std::format("{}    {} x {}", custom.area_id, custom.width, custom.height), {.56f, .92f, .82f, 1});
                return;
            }
        }
        label(frame, text.x, text.y + .084f * scale, .029f * scale, "Developer Test Area");
        return;
    }
    const auto& grid = content.areas[index];
    const auto& target = content.areas[destination];
    label(frame, text.x, text.y + .119f * scale, .025f * scale,
          std::format("{}    {} x {}", target.area_id, target.width, target.height), {.56f, .92f, .82f, 1});
    if (!grid.width || !grid.height) return;
    const auto height =
        std::min(stacked ? .52f : .88f,
                 (stacked ? .87f : .56f) * aspect * static_cast<f32>(grid.height) / static_cast<f32>(grid.width));
    const Vec2 size{height * static_cast<f32>(grid.width) / (aspect * static_cast<f32>(grid.height)), height};
    const Vec2 origin = center - size * .5f;
    draw_window(host, origin.x - .008f, origin.y - .012f, size.x + .016f, size.y + .024f);
    scenery(host, {grid.area_id, 0, 0, grid.width, grid.height}, origin, size);
    if (!region) {
        label(frame, text.x, text.y + .066f * scale, .028f * scale, "Area overview");
        return;
    }
    frame.counters.emplace_back("region", region->area);
    markers(host, *region, grid, destination, origin, size, aspect, scale, spot);
    if (world_map_is_fairy_village(destination, selected)) {
        frame.counters.emplace_back("fairy_village", 1u);
        label(frame, text.x, text.y + .168f * scale, .025f * scale, "Fairy Village  (Enter)", {1.0f, .84f, .52f, 1.0f});
    } else if (!spot) {
        const Vec2 badge{origin.x + size.x - .045f * scale / aspect, origin.y + .018f * scale};
        rect(frame, badge.x, badge.y, .036f * scale / aspect, .036f * scale, {0.08f, 0.14f, 0.24f, 0.9f}, 18);
        label(frame, badge.x + .011f * scale / aspect, badge.y + .004f * scale, .026f * scale, "?",
              {1.0f, .84f, .52f, 1.0f}, 19);
    }
    if (region->title < grid.messages.size()) {
        StrView name = grid.messages[region->title];
        while (name.starts_with(' ')) name.remove_prefix(1);
        label(frame, text.x, text.y + .066f * scale, .028f * scale, name);
    }
    const auto it = std::ranges::find_if(
        region->landmarks, [&](const Landmark& mark) { return mark.area == destination && mark.spot == spot; });
    if (it == region->landmarks.end()) return;
    draw_sprite(frame, it->caption, {panel.x + extent.x * .5f, text.y + .25f * scale}, .067f * scale, aspect, true, 15);
    if (spot) {
        frame.counters.emplace_back("spot", spot);
        label(frame, text.x, text.y + .29f * scale, .025f * scale, std::format("Fishing Spot {}", spot));
    }
    if (it->guide.empty()) return;
    const auto message = it->guide[std::min<usize>(chapter, it->guide.size() - 1)];
    if (message < grid.messages.size())
        guide_text(frame, grid.messages[message], {text.x, text.y + .29f * scale}, scale);
}
} // namespace bof3
