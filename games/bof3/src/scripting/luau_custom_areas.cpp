#include "luau_internal.hpp"
#include "luau_runtime.hpp"

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace bof3::scripting {

namespace {

constexpr u32 kAtlasBaseShade = 64u;
constexpr u32 kAtlasTileMulX = 37u;
constexpr u32 kAtlasTileMulY = 59u;
constexpr u32 kAtlasShadeMod = 128u;
constexpr u32 kAtlasGreenOffset = 16u;
constexpr u32 kAtlasBlueOffset = 24u;
constexpr usize kAtlasAlphaOffset = 3u;
constexpr u8 kOpaqueAlpha = 255u;
constexpr u32 kOpaqueWhiteArgb = 0xffffffffu;
constexpr f64 kMinTriggerExtent = 0.1;

[[nodiscard]] PlacementKind ParsePlacementKind(StrView kind) noexcept {
    if (kind == "actor" || kind == "npc") return PlacementKind::Actor;
    if (kind == "chest") return PlacementKind::Chest;
    if (kind == "warp" || kind == "portal") return PlacementKind::Warp;
    if (kind == "shop") return PlacementKind::Shop;
    if (kind == "inn") return PlacementKind::Inn;
    if (kind == "entrance") return PlacementKind::Entrance;
    if (kind == "gene") return PlacementKind::Gene;
    return PlacementKind::Decoration;
}

void ApplyAreaFloorTiles(FieldMap& map, const sim::PrototypeRecord& rec) {
    const auto floor_x = static_cast<u32>(std::max(0.0, detail::NumOr(rec, "floor_tile_x", 0.0)));
    const auto floor_y = static_cast<u32>(std::max(0.0, detail::NumOr(rec, "floor_tile_y", 0.0)));
    const auto alt_x = static_cast<u32>(std::max(0.0, detail::NumOr(rec, "floor_alt_tile_x", floor_x)));
    const auto alt_y = static_cast<u32>(std::max(0.0, detail::NumOr(rec, "floor_alt_tile_y", floor_y)));
    const u32 cols = detail::kDefaultAtlasTilesPerAxis;
    for (u32 y = 0u; y < map.height; ++y) {
        for (u32 x = 0u; x < map.width; ++x) {
            const bool alt = ((x + y) & 1u) != 0u;
            const u32 tx = (alt ? alt_x : floor_x) % cols;
            const u32 ty = (alt ? alt_y : floor_y) % cols;
            map.grid[usize{y} * map.width + x] = static_cast<u16>(ty * cols + tx);
        }
    }
}

void ApplyRegionCellHeight(std::array<f32, kQuadCornerCount>& cell, StrView ramp_dir, i32 dx, i32 dy, i32 rw, i32 rh,
                           f32 h_start, f32 h_end, bool has_height, f32 flat_h) noexcept {
    if (ramp_dir == "north" || ramp_dir == "south") {
        const f32 t0 = static_cast<f32>(dy) / static_cast<f32>(rh);
        const f32 t1 = static_cast<f32>(dy + 1) / static_cast<f32>(rh);
        const f32 a = (ramp_dir == "south") ? (h_start + (h_end - h_start) * t0) : (h_end + (h_start - h_end) * t0);
        const f32 b = (ramp_dir == "south") ? (h_start + (h_end - h_start) * t1) : (h_end + (h_start - h_end) * t1);
        cell = {a, a, b, b};
    } else if (ramp_dir == "east" || ramp_dir == "west") {
        const f32 t0 = static_cast<f32>(dx) / static_cast<f32>(rw);
        const f32 t1 = static_cast<f32>(dx + 1) / static_cast<f32>(rw);
        const f32 a = (ramp_dir == "east") ? (h_start + (h_end - h_start) * t0) : (h_end + (h_start - h_end) * t0);
        const f32 b = (ramp_dir == "east") ? (h_start + (h_end - h_start) * t1) : (h_end + (h_start - h_end) * t1);
        cell = {a, b, a, b};
    } else if (has_height) {
        cell = {flat_h, flat_h, flat_h, flat_h};
    }
}

void ApplyAreaRegion(FieldMap& map, const sim::PrototypeRecord& reg) {
    const u32 cols = detail::kDefaultAtlasTilesPerAxis;
    const auto rx = static_cast<i32>(detail::NumOr(reg, "x", 0.0));
    const auto ry = static_cast<i32>(detail::NumOr(reg, "y", 0.0));
    const auto rw = static_cast<i32>(std::max(1.0, detail::NumOr(reg, "w", 1.0)));
    const auto rh = static_cast<i32>(std::max(1.0, detail::NumOr(reg, "h", 1.0)));
    const auto code =
        static_cast<u8>(std::clamp(detail::NumOr(reg, "cell_code", 0.0), 0.0, static_cast<f64>(kOpaqueAlpha)));
    const bool has_code = reg.numbers.contains("cell_code");
    const bool has_height = reg.numbers.contains("height");
    const auto flat_h = static_cast<f32>(detail::NumOr(reg, "height", 0.0));
    const Str ramp_dir = detail::StrOr(reg, "ramp_dir", "none");
    const auto h_start = static_cast<f32>(detail::NumOr(reg, "height_start", flat_h));
    const auto h_end = static_cast<f32>(detail::NumOr(reg, "height_end", flat_h));
    const bool has_tile = reg.numbers.contains("tile_x") || reg.numbers.contains("tile_y");
    const auto tile_x = static_cast<u32>(std::max(0.0, detail::NumOr(reg, "tile_x", 0.0))) % cols;
    const auto tile_y = static_cast<u32>(std::max(0.0, detail::NumOr(reg, "tile_y", 0.0))) % cols;

    for (i32 dy = 0; dy < rh; ++dy) {
        for (i32 dx = 0; dx < rw; ++dx) {
            const i32 px = rx + dx;
            const i32 py = ry + dy;
            if (px < 0 || py < 0 || std::cmp_greater_equal(px, map.width) || std::cmp_greater_equal(py, map.height)) {
                continue;
            }
            const usize idx = usize{static_cast<u32>(py)} * map.width + static_cast<u32>(px);
            if (has_code) {
                map.tiles[idx] = code;
                map.cell_flags[idx] = DecodeCellCodeFlags(code);
            }
            if (has_tile) map.grid[idx] = static_cast<u16>(tile_y * cols + tile_x);
            ApplyRegionCellHeight(map.corner_heights[idx], ramp_dir, dx, dy, rw, rh, h_start, h_end, has_height,
                                  flat_h);
        }
    }
}

void ApplyAreaRegions(FieldMap& map, const sim::PrototypeDb& db, Span<const Str> region_ids, StrView area_id) {
    std::vector<const sim::PrototypeRecord*> regions;
    for (const auto& rid : region_ids) {
        const auto* reg = db.find("custom_area_region", rid);
        if (reg && detail::StrOr(*reg, "area") == area_id) regions.push_back(reg);
    }
    std::ranges::sort(regions, [](const sim::PrototypeRecord* a, const sim::PrototypeRecord* b) {
        const f64 oa = detail::NumOr(*a, "order", 0.0);
        const f64 ob = detail::NumOr(*b, "order", 0.0);
        return oa != ob ? oa < ob : a->id < b->id;
    });
    for (const auto* reg : regions) ApplyAreaRegion(map, *reg);
}

void ApplyAreaEntities(FieldMap& map, const sim::PrototypeDb& db, Span<const Str> entity_ids, StrView area_id) {
    u32 placement_id = 1u;
    for (const auto& eid : entity_ids) {
        const auto* ent = db.find("custom_area_entity", eid);
        if (!ent || detail::StrOr(*ent, "area") != area_id) continue;
        Placement p{};
        p.id = placement_id++;
        p.kind = ParsePlacementKind(detail::StrOr(*ent, "kind", "decoration"));
        p.position = {static_cast<f32>(detail::NumOr(*ent, "x", 0.0)), static_cast<f32>(detail::NumOr(*ent, "y", 0.0))};
        p.destination = {static_cast<f32>(detail::NumOr(*ent, "target_x", 0.0)),
                         static_cast<f32>(detail::NumOr(*ent, "target_y", 0.0))};
        p.value = static_cast<u32>(detail::NumOr(*ent, "value", 0.0));
        p.sprite = static_cast<u32>(detail::NumOr(*ent, "character_sprite", 0.0));
        p.paces = detail::FlagOr(*ent, "pace", false);
        const Str dialogue = detail::StrOr(*ent, "dialogue");
        if (!dialogue.empty()) {
            p.message_index = map.messages.size();
            map.messages.push_back(dialogue);
        }
        const Str target_kind = detail::StrOr(*ent, "target_kind");
        if (!target_kind.empty()) p.item_proto_id = core::StrID{target_kind}.hash;
        map.placements.push_back(std::move(p));
    }
}

void ApplyAreaTriggers(std::vector<CustomAreaTrigger>& triggers, u32 area_index, const sim::PrototypeDb& db,
                       Span<const Str> trigger_ids, StrView area_id) {
    for (const auto& tid : trigger_ids) {
        const auto* tr = db.find("custom_area_trigger", tid);
        if (!tr || detail::StrOr(*tr, "area") != area_id) continue;
        CustomAreaTrigger entry{};
        entry.id = tid;
        entry.area_index = area_index;
        entry.origin = {static_cast<f32>(detail::NumOr(*tr, "x", 0.0)), static_cast<f32>(detail::NumOr(*tr, "y", 0.0))};
        entry.size = {static_cast<f32>(std::max(kMinTriggerExtent, detail::NumOr(*tr, "w", 1.0))),
                      static_cast<f32>(std::max(kMinTriggerExtent, detail::NumOr(*tr, "h", 1.0)))};
        entry.once = detail::FlagOr(*tr, "once", false);
        entry.banner = detail::StrOr(*tr, "banner");
        entry.event_name = detail::StrOr(*tr, "event");
        entry.payload = detail::NumOr(*tr, "payload", 0.0);
        entry.warp_area = detail::StrOr(*tr, "warp_area");
        if (tr->numbers.contains("warp_x") || tr->numbers.contains("warp_y")) {
            entry.warp_pos = Vec2{static_cast<f32>(detail::NumOr(*tr, "warp_x", 0.0)),
                                  static_cast<f32>(detail::NumOr(*tr, "warp_y", 0.0))};
        }
        triggers.push_back(std::move(entry));
    }
}

[[nodiscard]] u32 PickCustomAreaIndex(const sim::PrototypeRecord& rec, u32& next_index) noexcept {
    u32 area_index = next_index;
    if (const auto it = rec.numbers.find("index"); it != rec.numbers.end() && it->second >= 0.0) {
        area_index = static_cast<u32>(it->second);
    } else if (const auto ait = rec.numbers.find("area_index"); ait != rec.numbers.end() && ait->second >= 0.0) {
        area_index = static_cast<u32>(ait->second);
    } else {
        ++next_index;
    }
    next_index = std::max(next_index, area_index + 1u);
    return area_index;
}

[[nodiscard]] bool ContainsTriggerPoint(const CustomAreaTrigger& tr, Vec2 position) noexcept {
    return position.x >= tr.origin.x && position.y >= tr.origin.y && position.x < tr.origin.x + tr.size.x &&
           position.y < tr.origin.y + tr.size.y;
}

void DispatchTriggerEffects(const CustomAreaTrigger& tr, u32 area_index, GameContext& ctx, const RuntimeHooks& hooks,
                            sim::LuauHost& host) {
    if (!tr.banner.empty()) {
        ctx.session.status_banner = tr.banner;
        if (hooks.on_notify) hooks.on_notify(tr.banner);
    }
    if (!tr.event_name.empty()) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(area_index)},
            {"payload", tr.payload},
            {"trigger_id", tr.id},
        };
        host.DispatchEvent(core::StrID{tr.event_name}, fields);
    }
}

} // namespace

namespace detail {

void BuildDefaultAtlas(FieldMap& map) {
    const u32 dim = kDefaultAreaTilePixels * kDefaultAtlasTilesPerAxis;
    map.atlas_width = dim;
    map.atlas_height = dim;
    map.atlas.resize(usize{dim} * usize{dim} * kRgbaChannels, byte{0});
    for (u32 y = 0u; y < dim; ++y) {
        for (u32 x = 0u; x < dim; ++x) {
            const u32 tx = x / kDefaultAreaTilePixels;
            const u32 ty = y / kDefaultAreaTilePixels;
            const usize off = (usize{y} * dim + x) * kRgbaChannels;
            const auto shade =
                static_cast<u8>(kAtlasBaseShade + ((tx * kAtlasTileMulX + ty * kAtlasTileMulY) % kAtlasShadeMod));
            map.atlas[off + 0u] = byte{shade};
            map.atlas[off + 1u] = byte{static_cast<u8>(shade + kAtlasGreenOffset)};
            map.atlas[off + 2u] = byte{static_cast<u8>(shade + kAtlasBlueOffset)};
            map.atlas[off + kAtlasAlphaOffset] = byte{kOpaqueAlpha};
        }
    }
}

FieldMap InitFlatAreaMap(StrView id, StrView display_name, u32 width, u32 height) {
    const usize cells = usize{width} * usize{height};
    FieldMap map{};
    map.area_id = Str{id};
    map.display_name = display_name.empty() ? Str{id} : Str{display_name};
    map.width = width;
    map.height = height;
    map.decoded_cell_count = static_cast<u32>(cells);
    map.tiles.assign(cells, 0u);
    map.corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    map.lifted_corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    map.cell_flags.assign(cells, CellFlags::None);
    map.grid.assign(cells, 0u);
    map.colors.assign(cells, kOpaqueWhiteArgb);
    BuildDefaultAtlas(map);
    return map;
}

void ApplyWallBorder(FieldMap& map) {
    const u32 w = map.width;
    const u32 h = map.height;
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const bool edge = (x == 0u || y == 0u || x + 1u == w || y + 1u == h);
            if (!edge) continue;
            const usize idx = usize{y} * w + x;
            map.tiles[idx] = kWallCellCode;
            map.cell_flags[idx] = DecodeCellCodeFlags(kWallCellCode);
        }
    }
}

} // namespace detail

void LuauRuntime::PublishAreaOverlay(u32 area_index, StrView id, StrView display_name, bool safe_zone, FieldMap&& map) {
    if (area_index >= m_overlay_content.areas.size()) {
        m_overlay_content.areas.resize(usize{area_index} + 1u);
    }
    m_overlay_content.areas[area_index] = std::move(map);
    auto manifest_it = std::ranges::find_if(
        m_overlay_content.area_manifest, [&](const AreaEntry& e) { return e.index == area_index || e.area_id == id; });
    if (manifest_it != m_overlay_content.area_manifest.end()) {
        manifest_it->area_id = Str{id};
        manifest_it->index = area_index;
    } else {
        m_overlay_content.area_manifest.push_back(AreaEntry{Str{id}, "", area_index});
    }
    m_domains.RegisterArea(systems::AreaEntry{
        .id = systems::AreaId{Str{id}},
        .world = {},
        .key = Str{id},
        .display_name = display_name.empty() ? Str{id} : Str{display_name},
        .data_script = {},
        .bgm_id = {},
        .safe_zone = safe_zone,
    });
}

void LuauRuntime::MaterializeCustomAreas() {
    m_custom_area_spawns.clear();
    m_custom_triggers.clear();
    const auto& db = m_host.Prototypes();
    const auto area_ids = db.Ids("custom_area");
    if (area_ids.empty()) return;

    u32 next_index = detail::kFirstCustomAreaIndex;
    for (const auto& entry : m_overlay_content.area_manifest) next_index = std::max(next_index, entry.index + 1u);

    const auto region_ids = db.Ids("custom_area_region");
    const auto entity_ids = db.Ids("custom_area_entity");
    const auto trigger_ids = db.Ids("custom_area_trigger");

    for (const auto& id : area_ids) {
        const auto* rec = db.find("custom_area", id);
        if (!rec) continue;
        const u32 area_index = PickCustomAreaIndex(*rec, next_index);
        const auto width = static_cast<u32>(std::clamp(detail::NumOr(*rec, "width", detail::kDefaultCustomAreaSize),
                                                       1.0, static_cast<f64>(detail::kMaxCustomAreaSize)));
        const auto height = static_cast<u32>(std::clamp(detail::NumOr(*rec, "height", detail::kDefaultCustomAreaSize),
                                                        1.0, static_cast<f64>(detail::kMaxCustomAreaSize)));
        const Str display_name = detail::StrOr(*rec, "name", id);
        FieldMap map = detail::InitFlatAreaMap(id, display_name, width, height);
        ApplyAreaFloorTiles(map, *rec);
        if (detail::FlagOr(*rec, "wall_border", false)) detail::ApplyWallBorder(map);
        ApplyAreaRegions(map, db, region_ids, id);
        ApplyAreaEntities(map, db, entity_ids, id);
        ApplyAreaTriggers(m_custom_triggers[area_index], area_index, db, trigger_ids, id);

        const Vec2 spawn{static_cast<f32>(detail::NumOr(*rec, "spawn_x", static_cast<f64>(width) * 0.5)),
                         static_cast<f32>(detail::NumOr(*rec, "spawn_y", static_cast<f64>(height) * 0.5))};
        m_custom_area_spawns.insert_or_assign(area_index, spawn);
        PublishAreaOverlay(area_index, id, display_name, detail::FlagOr(*rec, "safe_zone", false), std::move(map));
        if (const Str bgm_area = detail::StrOr(*rec, "bgm_area"); !bgm_area.empty()) {
            m_domains.RegisterArea(systems::AreaEntry{
                .id = systems::AreaId{id},
                .world = {},
                .key = id,
                .display_name = display_name,
                .data_script = {},
                .bgm_id = core::StrID{bgm_area},
                .safe_zone = detail::FlagOr(*rec, "safe_zone", false),
            });
        }
    }
}

usize LuauRuntime::StepCustomTriggers(u32 area_index, Vec2 position) {
    const auto it = m_custom_triggers.find(area_index);
    if (it == m_custom_triggers.end()) return 0u;
    usize fired = 0u;
    for (auto& tr : it->second) {
        if ((tr.once && tr.fired) || !ContainsTriggerPoint(tr, position)) continue;
        tr.fired = true;
        ++fired;
        DispatchTriggerEffects(tr, area_index, m_ctx, m_hooks, m_host);
        if (!tr.warp_area.empty()) {
            if (const auto target = m_overlay_content.FindAreaIndex(tr.warp_area)) {
                (void)WarpToArea(*target, tr.warp_pos, false);
            }
        }
    }
    return fired;
}

Opt<Vec2> LuauRuntime::CustomAreaSpawn(u32 area_index) const noexcept {
    const auto it = m_custom_area_spawns.find(area_index);
    return it != m_custom_area_spawns.end() ? Opt<Vec2>{it->second} : Opt<Vec2>{};
}

std::vector<u32> LuauRuntime::CustomAreaIndices() const {
    std::vector<u32> indices;
    indices.reserve(m_custom_area_spawns.size());
    for (const auto& [area_index, _] : m_custom_area_spawns) {
        indices.push_back(area_index);
    }
    std::ranges::sort(indices);
    return indices;
}

u32 LuauRuntime::RegisterCustomArea(StrView id, u32 width, u32 height, Vec2 spawn, StrView display_name,
                                    bool wall_border, bool safe_zone, Opt<u32> explicit_index) {
    u32 area_index = detail::kFirstCustomAreaIndex;
    if (explicit_index) {
        area_index = *explicit_index;
    } else if (const auto existing = m_overlay_content.FindAreaIndex(id)) {
        area_index = *existing;
    } else {
        for (const auto& entry : m_overlay_content.area_manifest) area_index = std::max(area_index, entry.index + 1u);
        for (const auto& [registered_idx, _] : m_custom_area_spawns) {
            area_index = std::max(area_index, registered_idx + 1u);
        }
    }

    const u32 clamped_w = std::clamp(width, 1u, detail::kMaxCustomAreaSize);
    const u32 clamped_h = std::clamp(height, 1u, detail::kMaxCustomAreaSize);
    FieldMap map = detail::InitFlatAreaMap(id, display_name, clamped_w, clamped_h);
    if (wall_border) detail::ApplyWallBorder(map);
    m_custom_area_spawns.insert_or_assign(area_index, spawn);
    PublishAreaOverlay(area_index, id, display_name, safe_zone, std::move(map));
    m_ctx.areas.Clear();
    m_ctx.content = &m_overlay_content;
    return area_index;
}

std::vector<CustomAreaTrigger> LuauRuntime::TriggersForArea(u32 area_index) const {
    const auto it = m_custom_triggers.find(area_index);
    return it != m_custom_triggers.end() ? it->second : std::vector<CustomAreaTrigger>{};
}

} // namespace bof3::scripting
