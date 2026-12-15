#include "custom_area_compiler.hpp"

#include <bof3/field_worldmap.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3 {

namespace {

using namespace openbof3::sdk::modding;

const FieldMap* find_retail_area(const GameContent& content, StrView id) {
    if (id.empty()) return nullptr;
    const auto it = std::ranges::find(content.areas, id, &FieldMap::area_id);
    return it == content.areas.end() ? nullptr : &*it;
}

const FieldMap* resolve_atlas_source(const GameContent& content, StrView requested) {
    if (const auto* exact = find_retail_area(content, requested); exact && !exact->atlas.empty()) return exact;
    if (const auto* mine = find_retail_area(content, "area002"); mine && !mine->atlas.empty()) return mine;
    for (const auto& area : content.areas) {
        if (!area.atlas.empty() && !area.grid.empty()) return &area;
    }
    return nullptr;
}

u16 atlas_capacity(const FieldMap& map) {
    const u32 cols = map.atlas_width / 16u;
    const u32 rows = map.atlas_height / 16u;
    const u32 cap = cols * rows;
    return static_cast<u16>(std::min<u32>(cap, std::numeric_limits<u16>::max()));
}

u16 resolve_tile_slot(const FieldMap* src, const CustomTileSource& tile, u16 cap, u16 fallback) {
    if (cap == 0u) return 0u;
    if (tile.explicit_slot && tile.slot > 0u && tile.slot < cap) return tile.slot;
    if (src && tile.use_coords && tile.x < src->width && tile.y < src->height) {
        const usize idx = static_cast<usize>(tile.y) * src->width + tile.x;
        if (idx < src->grid.size() && src->grid[idx] > 0u && src->grid[idx] < cap) {
            return src->grid[idx];
        }
    }
    return fallback;
}

u16 pick_fallback_floor(const FieldMap* src, u16 cap) {
    if (!src || cap == 0u) return 0u;
    // Prefer Dauna Mine's clean stone floor tile (38, 28) if in bounds.
    if (src->width > 38u && src->height > 29u) {
        const usize idx = 28u * src->width + 38u;
        if (idx < src->grid.size() && src->grid[idx] > 0u && src->grid[idx] < cap) return src->grid[idx];
    }
    for (const u16 slot : src->grid) {
        if (slot > 0u && slot < cap) return slot;
    }
    return 0u;
}

bool slot_is_visible(const FieldMap& src, u16 slot) {
    const u32 cols = src.atlas_width / 16u;
    if (cols == 0u || src.atlas.empty()) return true;
    const u32 tx = (slot % cols) * 16u;
    const u32 ty = (slot / cols) * 16u;
    if (tx + 16u > src.atlas_width || ty + 16u > src.atlas_height) return false;
    u64 luma = 0u;
    for (u32 y = 0u; y < 16u; ++y) {
        for (u32 x = 0u; x < 16u; ++x) {
            const usize off = (static_cast<usize>(ty + y) * src.atlas_width + (tx + x)) * 4u;
            if (off + 3u >= src.atlas.size()) continue;
            luma += static_cast<u64>(std::to_integer<u8>(src.atlas[off])) +
                    static_cast<u64>(std::to_integer<u8>(src.atlas[off + 1u])) +
                    static_cast<u64>(std::to_integer<u8>(src.atlas[off + 2u]));
        }
    }
    return luma > 256u * 30u;
}

u16 pick_fallback_wall(const FieldMap* src, u16 cap, u16 floor_fallback) {
    if (!src || cap == 0u) return floor_fallback;
    for (const MapQuad& face : src->geometry) {
        if (face.texture > 0u && face.texture < cap && slot_is_visible(*src, static_cast<u16>(face.texture)))
            return static_cast<u16>(face.texture);
    }
    return floor_fallback;
}

Opt<PlacementKind> parse_sprite_kind(StrView s) {
    if (s == "actor" || s == "npc") return PlacementKind::Actor;
    if (s == "chest") return PlacementKind::Chest;
    if (s == "shop") return PlacementKind::Shop;
    if (s == "inn") return PlacementKind::Inn;
    if (s == "camp") return PlacementKind::Camp;
    if (s == "gene") return PlacementKind::Gene;
    if (s == "decoration") return PlacementKind::Decoration;
    if (s == "warp" || s == "portal") return PlacementKind::Warp;
    return std::nullopt;
}

Opt<TargetKind> parse_target_kind(StrView s) {
    if (s == "bush") return TargetKind::Bush;
    if (s == "tree") return TargetKind::Tree;
    if (s == "locked_door" || s == "lock") return TargetKind::LockedDoor;
    if (s == "cracked_wall" || s == "wall") return TargetKind::CrackedWall;
    if (s == "heavy_rock" || s == "rock") return TargetKind::HeavyRock;
    if (s == "switch") return TargetKind::Switch;
    if (s == "crate") return TargetKind::Crate;
    return std::nullopt;
}

PlacementKind map_entity_kind(CustomEntityKind kind) noexcept {
    switch (kind) {
    case CustomEntityKind::Actor:
        return PlacementKind::Actor;
    case CustomEntityKind::Chest:
        return PlacementKind::Chest;
    case CustomEntityKind::Portal:
        return PlacementKind::Warp;
    case CustomEntityKind::Shop:
        return PlacementKind::Shop;
    case CustomEntityKind::Inn:
        return PlacementKind::Inn;
    case CustomEntityKind::Camp:
        return PlacementKind::Camp;
    case CustomEntityKind::Master:
        return PlacementKind::Master;
    case CustomEntityKind::Skills:
        return PlacementKind::Skills;
    case CustomEntityKind::Party:
        return PlacementKind::PartyStation;
    case CustomEntityKind::BattleSpawner:
        return PlacementKind::BattleSpawner;
    case CustomEntityKind::BossSpawner:
        return PlacementKind::BossSpawner;
    case CustomEntityKind::ActivityPortal:
        return PlacementKind::ActivityPortal;
    case CustomEntityKind::ChapterPortal:
        return PlacementKind::ChapterPortal;
    case CustomEntityKind::Gene:
        return PlacementKind::Gene;
    case CustomEntityKind::Target:
    case CustomEntityKind::Decoration:
        return PlacementKind::Decoration;
    }
    return PlacementKind::Actor;
}

void borrow_retail_sprite(const GameContent& content, StrView area_id, Opt<PlacementKind> wanted_kind, u32 index,
                          Placement& out) {
    const auto* area = find_retail_area(content, area_id);
    if (!area) return;
    u32 seen = 0u;
    const Placement* first_match = nullptr;
    for (const Placement& candidate : area->placements) {
        if (candidate.image.rgba.empty() && candidate.image.view.empty()) continue;
        if (wanted_kind && candidate.kind != *wanted_kind) continue;
        if (!first_match) first_match = &candidate;
        if (seen == index) {
            out.image = candidate.image;
            out.opened = candidate.opened;
            out.motion = candidate.motion;
            return;
        }
        ++seen;
    }
    if (first_match) {
        out.image = first_match->image;
        out.opened = first_match->opened;
        out.motion = first_match->motion;
    }
}

void build_cliff_geometry(FieldMap& out, u16 wall_slot) {
    if (wall_slot == 0u || out.width == 0u || out.height == 0u) return;
    constexpr f32 kEps = 0.01f;
    const auto w = out.width;
    const auto h = out.height;
    for (u32 z = 0u; z < h; ++z) {
        for (u32 x = 0u; x < w; ++x) {
            const usize idx = static_cast<usize>(z) * w + x;
            const auto& top = out.corner_heights[idx];
            const f32 fx = static_cast<f32>(x);
            const f32 fz = static_cast<f32>(z);
            // South exposed drop face (z -> z + 1)
            if (z + 1u < h) {
                const auto& below = out.corner_heights[idx + w];
                if (top[2] > below[0] + kEps || top[3] > below[1] + kEps) {
                    out.geometry.push_back({{Vec3{fx, top[2], fz + 1.0f}, Vec3{fx + 1.0f, top[3], fz + 1.0f},
                                             Vec3{fx, below[0], fz + 1.0f}, Vec3{fx + 1.0f, below[1], fz + 1.0f}},
                                            wall_slot});
                }
            }
            // North exposed drop face (z -> z - 1)
            if (z > 0u) {
                const auto& above = out.corner_heights[idx - w];
                if (top[0] > above[2] + kEps || top[1] > above[3] + kEps) {
                    out.geometry.push_back({{Vec3{fx + 1.0f, top[1], fz}, Vec3{fx, top[0], fz},
                                             Vec3{fx + 1.0f, above[3], fz}, Vec3{fx, above[2], fz}},
                                            wall_slot});
                }
            }
            // East exposed drop face (x -> x + 1)
            if (x + 1u < w) {
                const auto& right = out.corner_heights[idx + 1u];
                if (top[1] > right[0] + kEps || top[3] > right[2] + kEps) {
                    out.geometry.push_back({{Vec3{fx + 1.0f, top[3], fz + 1.0f}, Vec3{fx + 1.0f, top[1], fz},
                                             Vec3{fx + 1.0f, right[2], fz + 1.0f}, Vec3{fx + 1.0f, right[0], fz}},
                                            wall_slot});
                }
            }
            // West exposed drop face (x -> x - 1)
            if (x > 0u) {
                const auto& left = out.corner_heights[idx - 1u];
                if (top[0] > left[1] + kEps || top[2] > left[3] + kEps) {
                    out.geometry.push_back({{Vec3{fx, top[0], fz}, Vec3{fx, top[2], fz + 1.0f}, Vec3{fx, left[1], fz},
                                             Vec3{fx, left[3], fz + 1.0f}},
                                            wall_slot});
                }
            }
        }
    }
}

} // namespace

FieldMap compile_custom_area(const CustomAreaSpec& spec, const GameContent& content) {
    FieldMap out{};
    out.area_id = spec.id;
    out.display_name = spec.name.empty() ? spec.id : spec.name;
    out.width = spec.width;
    out.height = spec.height;
    out.is_mod_area = true;
    out.safe_zone = spec.safe_zone;
    out.all_items_shop = spec.all_items_shop;
    out.guaranteed_escape = spec.guaranteed_escape;
    out.unlock_sandbox_kit = spec.unlock_sandbox_kit;

    const usize count = static_cast<usize>(spec.width) * spec.height;
    out.decoded_cell_count = static_cast<u32>(count);
    out.tiles.assign(count, 0u);
    out.corner_heights.assign(count, std::array<f32, 4>{0.0f, 0.0f, 0.0f, 0.0f});
    out.cell_flags.assign(count, CellFlags::None);
    out.colors.assign(count, 0xffffffu);

    const FieldMap* atlas_src = resolve_atlas_source(content, spec.atlas_source);
    u16 cap = 0u;
    u16 floor_slot = 0u;
    u16 floor_alt_slot = 0u;
    u16 wall_slot = 0u;
    if (atlas_src) {
        out.atlas = atlas_src->atlas;
        out.atlas_width = atlas_src->atlas_width;
        out.atlas_height = atlas_src->atlas_height;
        cap = atlas_capacity(out);
        const u16 fallback_floor = pick_fallback_floor(atlas_src, cap);
        floor_slot = resolve_tile_slot(atlas_src, spec.default_floor, cap, fallback_floor);
        CustomTileSource alt_src = spec.default_floor_alt;
        if (!alt_src.use_coords && !alt_src.explicit_slot && spec.default_floor.use_coords &&
            spec.default_floor.y + 1u < atlas_src->height) {
            alt_src.use_coords = true;
            alt_src.x = spec.default_floor.x;
            alt_src.y = spec.default_floor.y + 1u;
        }
        floor_alt_slot = resolve_tile_slot(atlas_src, alt_src, cap, floor_slot);
        wall_slot =
            resolve_tile_slot(atlas_src, spec.default_wall, cap, pick_fallback_wall(atlas_src, cap, floor_slot));
        out.grid.resize(count);
        for (u32 z = 0u; z < spec.height; ++z) {
            const u16 row_slot = (z % 2u == 0u) ? floor_slot : floor_alt_slot;
            for (u32 x = 0u; x < spec.width; ++x) {
                out.grid[static_cast<usize>(z) * spec.width + x] = row_slot;
            }
        }
    }

    if (spec.wall_border) {
        for (u32 z = 0u; z < spec.height; ++z) {
            for (u32 x = 0u; x < spec.width; ++x) {
                const bool edge = x == 0u || z == 0u || x + 1u == spec.width || z + 1u == spec.height;
                if (!edge) continue;
                const usize idx = static_cast<usize>(z) * spec.width + x;
                out.tiles[idx] = 1u;
                out.cell_flags[idx] = CellFlags::Blocked;
                out.corner_heights[idx] = {0.5f, 0.5f, 0.5f, 0.5f};
                if (idx < out.grid.size() && wall_slot > 0u) out.grid[idx] = wall_slot;
            }
        }
    }

    // Apply declarative terrain regions (heights, ramps, 0x70 ledges, 0xB0..0xB8 ladders, tiles).
    for (const CustomAreaRegion& region : spec.regions) {
        const u16 region_slot = resolve_tile_slot(atlas_src, region.tile, cap, 0u);
        for (u32 dy = 0u; dy < region.h; ++dy) {
            for (u32 dx = 0u; dx < region.w; ++dx) {
                const u32 cx = region.x + dx;
                const u32 cy = region.y + dy;
                if (cx >= spec.width || cy >= spec.height) continue;
                const usize idx = static_cast<usize>(cy) * spec.width + cx;
                if (region.cell_code) {
                    const u8 code = *region.cell_code;
                    out.tiles[idx] = cell_code_is_blocked(code) ? 1u : 0u;
                    out.cell_flags[idx] = decode_cell_code_flags(code);
                }
                if (region.ramp_dir != CustomRampDir::None) {
                    out.corner_heights[idx] = compute_ramp_corners(region.ramp_dir, dx, dy, region.w, region.h,
                                                                   region.ramp_start, region.ramp_end);
                } else if (region.corners) {
                    out.corner_heights[idx] = *region.corners;
                } else if (region.height) {
                    out.corner_heights[idx] = {*region.height, *region.height, *region.height, *region.height};
                }
                if (region_slot > 0u && idx < out.grid.size()) {
                    out.grid[idx] = region_slot;
                }
                if (region.color) {
                    out.colors[idx] = *region.color;
                }
            }
        }
    }

    build_cliff_geometry(out, wall_slot);

    // Arrival entrance.
    Placement entrance{};
    entrance.kind = PlacementKind::Entrance;
    entrance.position = spec.spawn;
    out.placements.push_back(std::move(entrance));

    // Entities, NPCs, stations, portals, spawners, chests, and personal-action obstacles.
    u32 next_id = 1u;
    for (const CustomAreaEntity& entity : spec.entities) {
        Placement p{};
        p.id = next_id++;
        p.kind = map_entity_kind(entity.kind);
        p.position = entity.position;
        p.half_extent = entity.half_extent;
        p.label = entity.label;
        p.facing_left = entity.facing_left;
        p.value = entity.value;
        p.target_area = entity.target_area;
        if (entity.target_pos) p.destination = *entity.target_pos;
        p.target_activity = entity.target_activity;
        p.target_chapter = entity.target_chapter;
        p.target_sequence = entity.target_sequence;
        p.spawner_mode = entity.spawner_mode;
        p.control_event = entity.control_event;
        p.control_payload = entity.control_payload;

        if (!entity.dialogue.empty()) {
            p.message_index = out.messages.size();
            out.messages.push_back(entity.dialogue);
        }
        if (entity.kind == CustomEntityKind::Chest && entity.item_id > 0u) {
            p.item_proto_id = (static_cast<u64>(entity.item_category + 1u) << 32u) | entity.item_id;
        }
        if (entity.kind == CustomEntityKind::Target) {
            p.target = parse_target_kind(entity.target_kind);
        }
        if (entity.pace) {
            p.speed = 0.35f;
            p.route_loops = true;
            p.waypoints = {entity.position - Vec2{0.35f, 0.0f}, entity.position + Vec2{0.35f, 0.0f}};
        }

        // Reuse authentic retail disc sprites (never generate synthetic pixel placeholders!).
        if (entity.character_sprite) {
            p.sprite = 0x10000u | (*entity.character_sprite & 0xffffu);
        } else if (!entity.sprite_area.empty()) {
            borrow_retail_sprite(content, entity.sprite_area, parse_sprite_kind(entity.sprite_kind),
                                 entity.sprite_index, p);
        } else if (entity.kind == CustomEntityKind::Chest) {
            borrow_retail_sprite(content, "area103", PlacementKind::Chest, 0u, p);
        } else if (entity.kind == CustomEntityKind::Shop) {
            borrow_retail_sprite(content, "area000", PlacementKind::Shop, 0u, p);
        } else if (entity.kind == CustomEntityKind::Inn) {
            borrow_retail_sprite(content, "area000", PlacementKind::Inn, 0u, p);
        }

        out.placements.push_back(std::move(p));
    }

    // Spatial triggers.
    for (const CustomAreaTrigger& trig : spec.triggers) {
        out.mod_triggers.push_back(AreaTrigger{trig.id, trig.position, trig.position + trig.size, trig.once,
                                               trig.banner, trig.event_name, trig.payload, trig.warp_area,
                                               trig.warp_pos});
    }

    // Optional retail music zone.
    if (spec.bgm_track > 0u) {
        out.music_zones.push_back(MusicZone{
            {0.0f, 0.0f}, {static_cast<f32>(spec.width), static_cast<f32>(spec.height)}, 0u, spec.bgm_track, {}});
    } else if (!spec.bgm_area.empty()) {
        if (const auto* bgm_src = find_retail_area(content, spec.bgm_area); bgm_src && !bgm_src->music_zones.empty()) {
            out.music_zones.push_back(MusicZone{{0.0f, 0.0f},
                                                {static_cast<f32>(spec.width), static_cast<f32>(spec.height)},
                                                0u,
                                                bgm_src->music_zones.front().music,
                                                {}});
        }
    }

    return out;
}

Expected<std::vector<FieldMap>, Str> compile_custom_areas(const engine::sim::PrototypeDb& db,
                                                          const GameContent& content) {
    auto extracted = extract_custom_areas(db);
    if (!extracted) {
        Str msg = "Invalid custom_area definition";
        if (!extracted.error().empty()) {
            const auto& first = extracted.error().front();
            msg = first.category + ":" + first.id + " (" + first.field + "): " + first.message;
        }
        return std::unexpected(std::move(msg));
    }
    std::vector<FieldMap> compiled;
    compiled.reserve(extracted->size());
    for (const CustomAreaSpec& spec : *extracted) {
        compiled.push_back(compile_custom_area(spec, content));
    }
    return compiled;
}

} // namespace bof3
