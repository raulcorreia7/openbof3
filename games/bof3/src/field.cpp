#include "field.hpp"

#include <bof3/field_triggers.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/core/arena.hpp>
#include <foundation/base/bytes.hpp>

#include "draw.hpp"
#include "session.hpp"
#include "sprite.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <utility>

namespace bof3 {
namespace {

using engine::sim::InputSnapshot;
using engine::sim::SimWorld;
using engine::sim::Transform;

constexpr Vec4 ink{0.047f, 0.091f, 0.17f, 0.96f};
constexpr Vec4 gold{1.0f, 0.815f, 0.443f, 1.0f};
constexpr Vec4 cream{1.0f, 0.962f, 0.819f, 1.0f};
constexpr Vec4 jade{0.43f, 0.96f, 0.83f, 1.0f};
constexpr f32 diagonal = std::numbers::sqrt2_v<f32> * 0.5f;

// Retail placement images and labels share the same host lifetime as the terrain atlas.
struct FieldObject {
    PlacementKind kind;
    u32 value;
    const Placement* placement;
    Opt<usize> message_index{};
    Opt<u32> action_index{};
};

StrView object_name(PlacementKind kind) {
    switch (kind) {
    case PlacementKind::Chest:
        return "Chest";
    case PlacementKind::Warp:
        return "Warp";
    case PlacementKind::Shop:
        return "Shop";
    case PlacementKind::Inn:
        return "Inn";
    case PlacementKind::Camp:
        return "Camp";
    case PlacementKind::Gene:
        return "Dragon Gene";
    case PlacementKind::Actor:
        return "Talk";
    case PlacementKind::Master:
        return "Master";
    case PlacementKind::Skills:
        return "Skill Ink";
    case PlacementKind::PartyStation:
        return "Party & Genes";
    case PlacementKind::BattleSpawner:
        return "Battle Spawner";
    case PlacementKind::BossSpawner:
        return "Boss Spawner";
    case PlacementKind::ActivityPortal:
        return "Activity Portal";
    case PlacementKind::ChapterPortal:
        return "Chapter Portal";
    default:
        return {};
    }
}

Vec2 center(const AreaDef& map, usize index) {
    const usize row = index / map.width;
    return {static_cast<f32>(index % map.width) + 0.5f, static_cast<f32>(row) + 0.5f};
}

bool in_bounds(const AreaDef& map, Vec2 p) {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(map.width) && p.y < static_cast<f32>(map.height);
}

bool walkable(const AreaDef& map, Vec2 p) {
    return in_bounds(map, p) && is_cell_walkable(map, static_cast<u32>(p.x), static_cast<u32>(p.y));
}

bool gate_active(const FieldStory& story, u16 gate, u32 initial_chapter, u32 room) {
    if (gate == 0x4001u || gate == 0xfc01u) return true;
    if (gate == 0x4000u) return false;
    if (gate >= 0x2000u && gate < 0x4000u) {
        const u32 bank = ((gate >> 8u) & 31u) + ((gate & 255u) >> 6u);
        return !story.test(FieldStory::local_flag(bank, gate & 63u), initial_chapter, room);
    }
    return story.test(gate, initial_chapter, room);
}

engine::sim::BlendMode quad_blend_mode(const MapQuad& face) noexcept {
    if (!face.semi_transparent) return engine::sim::BlendMode::Alpha;
    switch (face.abr & 3u) {
    case 1u:
        return engine::sim::BlendMode::Additive;
    case 2u:
        return engine::sim::BlendMode::Subtractive;
    case 3u:
        return engine::sim::BlendMode::QuarterAdditive;
    default:
        return engine::sim::BlendMode::Alpha;
    }
}

Span<const std::array<f32, 4>> corner_heights_span(const Exploration& field) noexcept {
    if (!field.active_corner_heights.empty()) return field.active_corner_heights;
    if (field.data) return field.data->corner_heights;
    return {};
}

CellFlags cell_flags_at(const Exploration& field, usize idx) noexcept {
    if (idx < field.active_cell_flags.size()) return field.active_cell_flags[idx];
    if (field.data && idx < field.data->cell_flags.size()) return field.data->cell_flags[idx];
    return CellFlags::None;
}

void apply_cell_patches(Exploration& field, const FieldStory& story, u32 room) {
    if (!field.data) return;
    const auto& data = *field.data;
    const usize count = static_cast<usize>(data.width) * data.height;
    field.map.walkmesh_cells = data.tiles;
    field.active_cell_flags = data.cell_flags;
    field.active_corner_heights.clear();
    if (data.cell_patches.empty()) return;
    if (field.active_cell_flags.size() < count) field.active_cell_flags.resize(count, CellFlags::None);
    for (usize i = 0; i < count && i < field.terrain.size(); ++i) {
        field.terrain[i].corners = i < data.corner_heights.size() ? data.corner_heights[i] : std::array<f32, 4>{};
        field.terrain[i].texture = i < data.grid.size() ? data.grid[i] : 0u;
    }
    for (const CellPatch& patch : data.cell_patches) {
        if (patch.x >= data.width || patch.y >= data.height) continue;
        if (!gate_active(story, patch.gate, data.initial_chapter, room)) continue;
        const usize idx = static_cast<usize>(patch.y) * data.width + patch.x;
        if (patch.grid != 0u && idx < field.terrain.size()) {
            field.terrain[idx].texture = patch.grid;
        }
        const CellFlags eff_flags =
            (patch.flags != CellFlags::None || patch.code == 0u) ? patch.flags : decode_cell_code_flags(patch.code);
        field.active_cell_flags[idx] = eff_flags;
        if (idx < field.map.walkmesh_cells.size()) {
            field.map.walkmesh_cells[idx] = has_flag(eff_flags, CellFlags::Blocked) ? 1u : 0u;
        }
        if (patch.has_corners) {
            if (field.active_corner_heights.empty()) {
                field.active_corner_heights = data.corner_heights;
                if (field.active_corner_heights.size() < count) field.active_corner_heights.resize(count);
            }
            field.active_corner_heights[idx] = patch.corners;
            if (idx < field.terrain.size()) field.terrain[idx].corners = patch.corners;
        }
    }
}

bool blocked_by_actor(const Exploration& field, Vec2 from, Vec2 to) noexcept {
    constexpr f32 kBlockerRadiusSq = 0.38f * 0.38f;
    return std::ranges::any_of(field.solid_blockers, [&](Vec2 pos) {
        const Vec2 df = from - pos;
        const Vec2 dt = to - pos;
        const f32 dist_to_sq = glm::dot(dt, dt);
        return dist_to_sq < kBlockerRadiusSq && dist_to_sq < glm::dot(df, df);
    });
}

u8 step_facing(i32 dx, i32 dy) {
    if (dx > 0) return 3u;
    if (dx < 0) return 7u;
    if (dy > 0) return 5u;
    return 1u;
}

bool step_height_blocked(const Exploration& field, i32 fx, i32 fy, i32 tx, i32 ty) {
    const auto base_heights = corner_heights_span(field);
    if (!field.data || base_heights.empty() || (fx == tx && fy == ty)) return false;
    const auto w = field.map.width;
    const auto h = field.map.height;
    const auto from_idx = static_cast<usize>(fy) * w + static_cast<usize>(fx);
    const auto to_idx = static_cast<usize>(ty) * w + static_cast<usize>(tx);
    if (from_idx >= base_heights.size() || to_idx >= base_heights.size()) return false;
    const i32 dx = tx - fx;
    const i32 dy = ty - fy;
    const Vec2 edge{static_cast<f32>(std::min(fx, tx)) + (dx != 0 ? 0.5f : 0.0f),
                    static_cast<f32>(std::min(fy, ty)) + (dy != 0 ? 0.5f : 0.0f)};
    const u8 mode = step_facing(dx, dy);
    const auto step0 = sample_terrain_step(w, h, base_heights, edge, mode);
    if (!step0.too_high()) return false;
    const bool has_lift = !field.data->lifted_corner_heights.empty() &&
                          to_idx < field.data->lifted_corner_heights.size() &&
                          from_idx < field.data->lifted_corner_heights.size() &&
                          (field.data->lifted_corner_heights[from_idx] != base_heights[from_idx] ||
                           field.data->lifted_corner_heights[to_idx] != base_heights[to_idx]);
    if (has_lift) {
        const auto step1 = sample_terrain_step(w, h, field.data->lifted_corner_heights, edge, mode);
        if (!step1.too_high()) return false;
    }
    return true;
}

bool can_step(const Exploration& field, Vec2 from, Vec2 to) {
    if (!in_bounds(field.map, from) || !in_bounds(field.map, to)) return false;
    if (blocked_by_actor(field, from, to)) return false;
    const i32 fx = static_cast<i32>(from.x);
    const i32 fy = static_cast<i32>(from.y);
    const i32 tx = static_cast<i32>(to.x);
    const i32 ty = static_cast<i32>(to.y);
    if (walkable(field.map, to)) return !step_height_blocked(field, fx, fy, tx, ty);
    if (!field.data) return false;
    const usize from_idx = static_cast<usize>(fy) * field.map.width + static_cast<usize>(fx);
    const usize to_idx = static_cast<usize>(ty) * field.map.width + static_cast<usize>(tx);
    if (to_idx >= field.map.walkmesh_cells.size()) return false;
    const CellFlags from_flags = cell_flags_at(field, from_idx);
    const CellFlags to_flags = cell_flags_at(field, to_idx);
    if (!is_split_layer_passable(from_flags, to_flags)) return false;
    return !step_height_blocked(field, fx, fy, tx, ty);
}

Vec3 ground(const Exploration& field, Vec2 p, bool use_lifted = false) {
    const usize idx = static_cast<usize>(p.y) * field.map.width + static_cast<usize>(p.x);
    const bool lifted = use_lifted && field.data && idx < field.data->lifted_corner_heights.size();
    const auto& corners = lifted ? field.data->lifted_corner_heights[idx] : field.terrain[idx].corners;
    const Vec2 fraction = glm::fract(p);
    const f32 low = std::lerp(corners[0], corners[1], fraction.x);
    const f32 high = std::lerp(corners[2], corners[3], fraction.x);
    return {p.x, std::lerp(low, high, fraction.y), p.y};
}

struct FieldEntry {
    std::vector<Vec2> largest;
    Opt<Vec2> entrance;
};

// Prefer the largest connected region. The visual center of an area is often an inaccessible void.
FieldEntry reachable_cells(const AreaDef& map, const FieldMap& data) {
    FieldEntry entry;
    const auto entrance = std::ranges::find(data.placements, PlacementKind::Entrance, &Placement::kind);
    if (entrance != data.placements.end()) entry.entrance = entrance->position;
    std::vector<u8> visited = map.walkmesh_cells;
    std::vector<Vec2> cells;
    for (usize i = 0; i < visited.size(); ++i) {
        if (visited[i] != 0u) continue;
        cells.clear();
        bool only_thresholds = true;
        const auto enqueue = [&](usize j) {
            if (visited[j] != 0u) return;
            visited[j] = 1u;
            if (j >= data.cell_flags.size() || !has_flag(data.cell_flags[j], CellFlags::Threshold))
                only_thresholds = false;
            cells.push_back(center(map, j));
        };
        enqueue(i);
        // This queue grows while visiting a region, so no iterator may survive enqueue().
        usize head = 0;
        while (head < cells.size()) {
            const Vec2 p = cells[head++];
            const usize j = static_cast<usize>(p.y) * map.width + static_cast<usize>(p.x);
            if (j % map.width != 0u) enqueue(j - 1);
            if ((j + 1) % map.width != 0u) enqueue(j + 1);
            if (j >= map.width) enqueue(j - map.width);
            if (j + map.width < visited.size()) enqueue(j + map.width);
        }
        // The map picker skips disconnected exit pads (AREA137). A small
        // region with a path off the threshold (AREA103) is a valid entry.
        if (only_thresholds) {
            if (entry.entrance && std::ranges::contains(cells, glm::floor(*entry.entrance) + Vec2{.5f}))
                entry.entrance.reset();
            continue;
        }
        if (cells.size() > entry.largest.size()) cells.swap(entry.largest);
    }
    return entry;
}

Vec2 arrival(const AreaDef& map, Span<const Vec2> cells, Span<const u32> colors) {
    Vec2 mean{};
    for (const Vec2 p : cells) mean += p;
    mean /= static_cast<f32>(cells.size());
    // Outdoor maps can include large, completely black but passable cells around the actual route.
    const auto visible = [&](Vec2 p) {
        if (!walkable(map, p)) return false;
        const usize index = static_cast<usize>(p.y) * map.width + static_cast<usize>(p.x);
        return index >= colors.size() || (colors[index] & 0x00ffffffu) != 0u;
    };
    const auto cost = [&](Vec2 p) {
        f32 result = glm::distance(p, mean);
        constexpr std::array<Vec2, 4> diagonals{{{-1, -1}, {-1, 1}, {1, -1}, {1, 1}}};
        for (const Vec2 offset : diagonals) {
            if (!visible(p + offset)) result += 7.0f;
            if (!visible(p + offset * 2.0f)) result += 5.0f;
        }
        return std::pair{!visible(p), result};
    };
    return *std::ranges::min_element(cells, std::less<>{}, cost);
}

Str chest_key(const AreaDef& map, const FieldObject& object) {
    if (!object.placement) return "bof3.chest." + map.area_id;
    return std::format("bof3.chest.{}.{}", map.area_id, object.placement->id);
}

Str target_key(const AreaDef& map, const FieldObject& object) {
    return std::format("bof3.target.{}.{}", map.area_id, object.placement ? object.placement->id : object.value);
}

void block(AreaDef& map, Vec3 point, bool closed) {
    map.walkmesh_cells[static_cast<usize>(point.z) * map.width + static_cast<usize>(point.x)] = closed ? 1u : 0u;
}

void spawn_target(SimWorld& world, Exploration& field, entt::entity e, const FieldObject& object, TargetKind kind) {
    auto& position = world.registry().get<Transform>(e).position;
    const auto key = target_key(field.map, object);
    FieldActionTarget target{StrId{key}, kind, position};
    const auto bytes = world.mod_saves().get(key);
    if (bytes && bytes->size() == 9) {
        const auto coord = [&](usize offset) {
            return std::bit_cast<f32>(foundation::base::load_le<u32>(bytes->data() + offset));
        };
        const Vec2 p{coord(1), coord(5)};
        if (in_bounds(field.map, p)) {
            target.activated = true;
            target.destroyed = bytes->front() != byte{};
            block(field.map, position, false);
            position = target.position = ground(field, p);
        }
    }
    const bool opened = target.destroyed || (target.activated && kind == TargetKind::LockedDoor);
    if (kind != TargetKind::Switch) block(field.map, position, !opened);
    world.registry().emplace<FieldActionTarget>(e, target);
}

void spawn_object(SimWorld& world, Exploration& field, Vec2 position, const FieldObject& object,
                  Opt<TargetKind> target = std::nullopt) {
    if (!in_bounds(field.map, position)) return;
    const auto name = object_name(object.kind);
    const bool chest = object.kind == PlacementKind::Chest;
    Opt<Interactable> action;
    const bool has_actor_action =
        object.message_index || object.action_index || (object.placement && !object.placement->control_event.empty());
    if (!name.empty() && (object.kind != PlacementKind::Actor || has_actor_action)) {
        // Shopkeepers and innkeepers can stand two tiles behind a solid counter.
        const bool counter =
            object.placement && (object.kind == PlacementKind::Shop || object.kind == PlacementKind::Inn);
        action = Interactable{StrId{name},
                              chest ? InteractionKind::SearchSpot : InteractionKind::Talk,
                              counter ? 2.5f : 1.5f,
                              "field.interact"_id,
                              chest ? object.value : 0,
                              chest && world.mod_saves().get(chest_key(field.map, object)).has_value()};
    }

    ActorLocomotion route{};
    if (object.placement && object.placement->paces) {
        route.mode = LocomotionMode::Pace;
        route.speed = object.placement->speed > 0.0f ? object.placement->speed : 0.8f;
        route.pause_seconds = object.placement->pause_seconds;
        for (const Vec2 waypoint : object.placement->waypoints) {
            if (in_bounds(field.map, waypoint)) route.waypoints.push_back(ground(field, waypoint));
        }
        if (route.waypoints.empty()) {
            const Vec2 left = position - Vec2{0.5f, 0.0f};
            const Vec2 right = position + Vec2{0.5f, 0.0f};
            if (walkable(field.map, left) && walkable(field.map, right)) {
                route.waypoints = {ground(field, left), ground(field, right)};
            } else {
                route.mode = LocomotionMode::Idle;
            }
        }
    } else if (object.placement && object.placement->speed > 0 && !object.placement->waypoints.empty()) {
        route.mode = object.placement->route_loops ? LocomotionMode::Route : LocomotionMode::Walk;
        route.speed = object.placement->speed;
        route.pause_seconds = object.placement->pause_seconds;
        for (const Vec2 waypoint : object.placement->waypoints) {
            if (in_bounds(field.map, waypoint)) route.waypoints.push_back(ground(field, waypoint));
        }
    } else if (field.map.area_id == "dev_gym" && object.kind == PlacementKind::Shop) {
        route.mode = LocomotionMode::Pace;
        route.speed = 0.3f;
        route.waypoints = {ground(field, position - Vec2{0.22f, 0}), ground(field, position + Vec2{0.22f, 0})};
    }
    const auto entity = spawn_field_actor(world, name, ground(field, position), std::move(route), action);
    world.registry().emplace<FieldObject>(entity, object);
    if (target) spawn_target(world, field, entity, object, *target);
}

bool can_return(const SceneDispatch* dispatch) {
    return dispatch && !dispatch->return_stack.empty();
}

void populate(SimWorld& world, Exploration& field, Vec3 player, const PartyRoster& roster, const FieldStory& progress,
              const SceneDispatch* dispatch, bool entering = false) {
    const auto& data = *field.data;
    const auto origin = field.origin;
    const auto* zone = data.zone({player.x, player.z});
    const Opt<u32> room = zone ? Opt<u32>{zone->room} : progress.room;
    auto leader = progress.leader;
    if (!roster.active.empty()) {
        // Game_IsLeaderEqual compares the PL character ID, including alternate appearances.
        const auto actor = roster.active.front();
        if (const auto* look = world.registry().try_get<FieldAppearance>(actor)) {
            leader = look->character;
        } else if (const auto* name = world.registry().try_get<MemberName>(actor)) {
            leader = name->name == "Whelp" ? Opt<u32>{10} : character_record(name->name);
        }
    }
    if (!entering && field.story.leader == leader && field.story.same_progress(progress) && field.story.room == room &&
        field.has_return == can_return(dispatch))
        return;
    field.story = progress;
    field.story.room = room;
    field.story.leader = leader;
    const auto& story = field.story;
    field.has_return = can_return(dispatch);
    apply_cell_patches(field, story, room.value_or(0u));
    field.solid_blockers.clear();
    for (const entt::entity e : world.registry().view<FieldObject>()) world.registry().destroy(e);
    if (const auto area_num = parse_area_index(data.area_id); area_num && story.scenario) {
        spawn_area_triggers(world, *story.scenario, *area_num);
    } else {
        auto stale = world.registry().view<FieldTrigger>();
        world.registry().destroy(stale.begin(), stale.end());
    }
    for (const Placement& actor : data.placements) {
        if (data.area_id == "dev_gym") break;
        if (actor.kind == PlacementKind::Entrance || !actor.active(story, data)) continue;
        if (actor.return_to_previous && !field.has_return) continue;
        if (actor.blocks_walk && actor.kind != PlacementKind::Warp) {
            field.solid_blockers.push_back(actor.position);
        }
        FieldObject object{actor.kind, actor.value, &actor};
        object.action_index = actor.action(story, data);
        const auto line = actor.message(story, data);
        if (line && *line < data.messages.size() && !data.messages[*line].empty()) object.message_index = line;
        spawn_object(world, field, actor.position, object, actor.target);
    }
    if (data.area_id != "dev_gym" || field.preview) return;

    // These five training stations exist only on the custom developer map.
    const auto station = [&](PlacementKind kind, Vec2 offset, u32 value = 0) {
        spawn_object(world, field, origin + offset, {kind, value, nullptr});
    };
    station(PlacementKind::Chest, {2, -2}, 150);
    station(PlacementKind::Shop, {-2, 2});
    station(PlacementKind::Warp, {-3, -3});
    station(PlacementKind::Inn, {4, 1});
    station(PlacementKind::Camp, {1, 4});
    const auto practice = [&](TargetKind kind, Vec2 offset) {
        spawn_object(world, field, origin + offset, {PlacementKind::Decoration, std::to_underlying(kind), nullptr},
                     kind);
    };
    practice(TargetKind::Bush, {1, 1});
    practice(TargetKind::Tree, {4, 4});
    practice(TargetKind::HeavyRock, {4, -4});
    practice(TargetKind::LockedDoor, {-4, 4});
    practice(TargetKind::CrackedWall, {-4, 0});
    practice(TargetKind::Switch, {0, -4});
}

Vec2 down_axis_for_yaw(f32 yaw_rad) {
    return {std::copysign(diagonal, -std::sin(yaw_rad)), std::copysign(diagonal, -std::cos(yaw_rad))};
}

Vec2 down_axis(const CameraRig& camera) {
    return down_axis_for_yaw(camera.yaw_rad);
}

Vec2 move_axis(const InputSnapshot& input, const CameraRig& camera) {
    using namespace engine::sim;
    const auto held = [&](u32 mask) { return (input.held_mask & mask) != 0u ? 1.0f : 0.0f; };
    const f32 x = input.move_x + held(HostInputRight) - held(HostInputLeft);
    const f32 y = input.move_y + held(HostInputDown) - held(HostInputUp);
    const f32 length = std::hypot(x, y);
    if (!std::isfinite(length) || length < 0.15f) return {};
    const Vec2 down = down_axis(camera);
    return (Vec2{down.y, -down.x} * x + down * y) / std::max(1.0f, length);
}

TriggerContext build_trigger_context(const FieldStory& story, u32 chapter, u32 room, u32 party_size) {
    TriggerContext ctx{};
    ctx.room = room;
    ctx.party_size = party_size;
    ctx.leader_id = story.leader.value_or(0u);
    ctx.flags = chapter_flag_mask(story, chapter);
    ctx.script_var1 = story.script_vars[1] >= 0 ? static_cast<u32>(story.script_vars[1]) : 0u;
    ctx.facing = (chapter == 11u || chapter == 13u) ? 0u : 1u;
    ctx.current_step = room;
    return ctx;
}

bool try_start_ladder(Exploration& field, Vec3 player, Vec2 from, Vec2 candidate) {
    if (!field.data || !in_bounds(field.map, from) || !in_bounds(field.map, candidate)) return false;
    const i32 fx = static_cast<i32>(from.x);
    const i32 fy = static_cast<i32>(from.y);
    const i32 tx = static_cast<i32>(candidate.x);
    const i32 ty = static_cast<i32>(candidate.y);
    const i32 dx = tx - fx;
    const i32 dy = ty - fy;
    if ((dx == 0) == (dy == 0)) return false;
    const usize to_idx = static_cast<usize>(ty) * field.map.width + static_cast<usize>(tx);
    const CellFlags to_flags = cell_flags_at(field, to_idx);
    const u8 facing = step_facing(dx, dy);
    if (!is_ladder_facing_allowed(to_flags, facing) && !is_ladder_climb_up_allowed(to_flags, facing)) return false;
    i32 lx = tx + dx;
    i32 ly = ty + dy;
    while (lx >= 0 && ly >= 0 && std::cmp_less(lx, field.map.width) && std::cmp_less(ly, field.map.height)) {
        const usize idx = static_cast<usize>(ly) * field.map.width + static_cast<usize>(lx);
        if (!has_flag(cell_flags_at(field, idx), CellFlags::Ladder)) break;
        lx += dx;
        ly += dy;
    }
    const Vec2 landing{static_cast<f32>(lx) + 0.5f, static_cast<f32>(ly) + 0.5f};
    if (!walkable(field.map, landing)) return false;
    const Vec3 dest = ground(field, landing);
    const f32 span = std::max(0.6f, glm::distance(player, dest));
    field.ladder = ActiveLadder{player, dest, 0.0f, span / 3.0f, true};
    field.facing = {static_cast<f32>(dx), 0.0f, static_cast<f32>(dy)};
    return true;
}

bool try_start_ledge_jump(Exploration& field, Vec3 player, Vec2 from, Vec2 candidate) {
    const auto base_heights = corner_heights_span(field);
    if (!field.data || base_heights.empty() || !in_bounds(field.map, from) || !in_bounds(field.map, candidate))
        return false;
    const i32 fx = static_cast<i32>(from.x);
    const i32 fy = static_cast<i32>(from.y);
    const i32 tx = static_cast<i32>(candidate.x);
    const i32 ty = static_cast<i32>(candidate.y);
    if (fx == tx && fy == ty) return false;
    const usize from_idx = static_cast<usize>(fy) * field.map.width + static_cast<usize>(fx);
    if (!has_flag(cell_flags_at(field, from_idx), CellFlags::Ledge)) return false;
    const Vec2 landing{static_cast<f32>(tx) + 0.5f, static_cast<f32>(ty) + 0.5f};
    if (!walkable(field.map, landing)) return false;
    const f32 from_h = sample_terrain_height(field.map.width, field.map.height, base_heights,
                                             {static_cast<f32>(fx), static_cast<f32>(fy)});
    const f32 to_h = sample_terrain_height(field.map.width, field.map.height, base_heights,
                                           {static_cast<f32>(tx), static_cast<f32>(ty)});
    if (from_h <= to_h + kMaxStepRiseTiles) return false;
    const Vec3 dest = ground(field, landing, false);
    field.jump = ActiveJump{player, dest, 0.0f, 0.22f, 0.55f, true};
    field.on_lifted_layer = false;
    const Vec2 dir = glm::normalize(Vec2{dest.x - player.x, dest.z - player.z});
    field.facing = {dir.x, 0.0f, dir.y};
    field.pending_audio.push_back({3u, 0.75f, player, true});
    return true;
}

void update_lifted_layer(Exploration& field, Vec2 from, Vec2 to, f32 current_y) {
    if (!field.data || field.data->lifted_corner_heights.empty()) {
        field.on_lifted_layer = false;
        return;
    }
    const auto base_heights = corner_heights_span(field);
    const usize to_idx = static_cast<usize>(to.y) * field.map.width + static_cast<usize>(to.x);
    if (to_idx >= field.data->lifted_corner_heights.size() || to_idx >= base_heights.size()) return;
    const bool has_diff = field.data->lifted_corner_heights[to_idx] != base_heights[to_idx];
    const CellFlags to_flags = cell_flags_at(field, to_idx);
    if (!has_flag(to_flags, CellFlags::SplitLayer) && !has_diff) {
        field.on_lifted_layer = false;
        return;
    }
    const f32 base_y = ground(field, to, false).y;
    const f32 lift_y = ground(field, to, true).y;
    if (std::abs(lift_y - base_y) < 1e-4f) {
        if (!has_flag(to_flags, CellFlags::SplitLayer)) field.on_lifted_layer = false;
        return;
    }
    const i32 fx = static_cast<i32>(from.x);
    const i32 fy = static_cast<i32>(from.y);
    const i32 tx = static_cast<i32>(to.x);
    const i32 ty = static_cast<i32>(to.y);
    if (fx != tx || fy != ty) {
        const i32 dx = tx - fx;
        const i32 dy = ty - fy;
        const Vec2 edge{static_cast<f32>(std::min(fx, tx)) + (dx != 0 ? 0.5f : 0.0f),
                        static_cast<f32>(std::min(fy, ty)) + (dy != 0 ? 0.5f : 0.0f)};
        const u8 mode = step_facing(dx, dy);
        const bool base_blocked =
            sample_terrain_step(field.map.width, field.map.height, base_heights, edge, mode).too_high();
        const bool lift_blocked =
            sample_terrain_step(field.map.width, field.map.height, field.data->lifted_corner_heights, edge, mode)
                .too_high();
        if (base_blocked && !lift_blocked) {
            field.on_lifted_layer = true;
            return;
        }
        if (!base_blocked && lift_blocked) {
            field.on_lifted_layer = false;
            return;
        }
    }
    field.on_lifted_layer = std::abs(current_y - lift_y) < std::abs(current_y - base_y);
}

f32 move_player(Exploration& field, SimWorld& world, const PartyRoster& roster, Vec3& player, Vec2 motion) {
    Vec2 p{player.x, player.z};
    const auto steps = static_cast<u32>(std::ceil(glm::length(motion) / 0.2f));
    field.trigger_x.reset();
    field.trigger_pos.reset();
    field.trigger_scene.reset();
    const auto& story = field.story;
    const auto room = story.room.value_or(0u);
    const auto area_num = parse_area_index(field.map.area_id);
    const bool triggers_active = area_num && story.scenario && story.chapter == story.scenario && story.scene == 0u;
    const bool mine_armed =
        triggers_active && *story.scenario == 0u && story.room.has_value() && story.test(0x0205, 0, room);
    const bool chapter_triggers = triggers_active && (*story.scenario >= 1u && *story.scenario <= 15u);
    const TriggerContext trigger_ctx =
        (mine_armed || chapter_triggers)
            ? build_trigger_context(story, *story.scenario, room, static_cast<u32>(roster.active.size()))
            : TriggerContext{};
    f32 distance = 0;
    for (u32 i = 0; i < steps; ++i) {
        // Resolve each axis separately so that the party can slide along a blocked ledge.
        const Vec2 from = p;
        const Vec2 next = p + motion / static_cast<f32>(steps);
        if (mine_armed) {
            if (const auto hit = probe_field_triggers(world, from, next, trigger_ctx)) {
                if (hit->effect.scene != 0u) field.trigger_x = next.x;
                if (hit->effect.blocks_step) break;
            }
        } else if (chapter_triggers) {
            if (const auto hit = probe_field_triggers(world, from, next, trigger_ctx)) {
                field.trigger_pos = hit->position;
                if (hit->effect.blocks_step) break;
            }
            if (*story.scenario == 1u) {
                const i32 ix = static_cast<i32>(std::floor(next.x));
                const i32 iy = static_cast<i32>(std::floor(next.y));
                // In-scene position listeners from Scene_RooftopConfrontationRun (AREA023)
                // and Scene_RunNueHunt (AREA022).
                if (*area_num == 23u && !story.test(0x0209, 1, 0) && (ix == 27 || ix == 28) && iy < 36) {
                    field.trigger_scene = ScenarioTarget{8, 1};
                    break;
                }
                if (*area_num == 22u) {
                    if (story.test(0x020b, 1, 0) && !story.test(0x020c, 1, 0) && iy == 13 && ix >= 91 && ix <= 94) {
                        field.trigger_scene = ScenarioTarget{9, 4};
                        break;
                    }
                    if (story.test(0x0210, 1, 0) && !story.test(0x0212, 1, 0) && iy < 43 && ix >= 61 && ix <= 63) {
                        field.trigger_scene = ScenarioTarget{9, 30};
                        break;
                    }
                    if (story.test(0x0210, 1, 0) && next.x >= 62.f && next.x <= 63.5f && next.y >= 72.f &&
                        next.y <= 72.75f) {
                        field.trigger_scene = ScenarioTarget{10, 0};
                        break;
                    }
                }
            }
        }
        if (can_step(field, p, {next.x, p.y})) {
            p.x = next.x;
        } else if (try_start_ladder(field, player, p, {next.x, p.y}) ||
                   try_start_ledge_jump(field, player, p, {next.x, p.y})) {
            break;
        }
        if (can_step(field, p, {p.x, next.y})) {
            p.y = next.y;
        } else if (try_start_ladder(field, player, p, {p.x, next.y}) ||
                   try_start_ledge_jump(field, player, p, {p.x, next.y})) {
            break;
        }
        distance += glm::distance(from, p);
        update_lifted_layer(field, from, p, player.y);
        player = ground(field, p, field.on_lifted_layer);
        if (field.trail.breadcrumbs.empty() || glm::distance(player, field.trail.breadcrumbs.front()) > 0.15f) {
            record_leader_breadcrumb(field.trail, player);
        }
        if (field.data && !field.data->mod_triggers.empty()) {
            const auto& trigs = field.data->mod_triggers;
            if (field.fired_mod_triggers.size() != trigs.size()) field.fired_mod_triggers.assign(trigs.size(), 0u);
            for (usize ti = 0; ti < trigs.size(); ++ti) {
                const auto& trig = trigs[ti];
                if (trig.once && field.fired_mod_triggers[ti] != 0u) continue;
                const bool was_in =
                    from.x >= trig.min.x && from.y >= trig.min.y && from.x < trig.max.x && from.y < trig.max.y;
                const bool now_in = p.x >= trig.min.x && p.y >= trig.min.y && p.x < trig.max.x && p.y < trig.max.y;
                if (!now_in || was_in) continue;
                field.fired_mod_triggers[ti] = 1u;
                if (!trig.event_name.empty()) {
                    world.events().enqueue(engine::sim::LuauNamedEvent{StrId{trig.event_name}, trig.payload});
                }
                if (!trig.banner.empty()) {
                    field.message = trig.banner;
                    field.message_timer = 2.5f;
                }
                if (!trig.warp_area.empty()) {
                    field.destination = trig.warp_area;
                    field.destination_position = trig.warp_pos.value_or(Vec2{});
                    field.mod_trigger_warp = true;
                    break;
                }
            }
            if (field.mod_trigger_warp) break;
        }
        if (field.trigger_x || field.trigger_pos || field.trigger_scene) break;
    }
    if (!roster.active.empty()) {
        world.registry().emplace_or_replace<Transform>(roster.active.front(), Transform{player});
        field.trail.max_breadcrumbs = field.trail.spacing_steps * roster.active.size();
        update_follower_chain(world, roster, field.trail);
    }
    return distance;
}

entt::entity nearby(const SimWorld& world, const Exploration& field, Vec3 player) {
    const entt::entity facing = probe_interactable(world, player, field.facing);
    if (facing != entt::null && world.registry().all_of<FieldObject>(facing)) return facing;
    auto view = world.registry().view<const Transform, const Interactable, const FieldObject>();
    f32 nearest = std::numeric_limits<f32>::max();
    entt::entity target = entt::null;
    for (const entt::entity e : view) {
        Vec3 point = view.get<const Transform>(e).position;
        const auto* placement = view.get<const FieldObject>(e).placement;
        if (placement && placement->half_extent != Vec2{}) {
            // A doorway can span many tiles. Probe the nearest part of the full segment.
            const Vec2 extent = glm::max(placement->half_extent, Vec2{});
            const Vec2 offset = glm::clamp(Vec2{player.x, player.z} - placement->position, -extent, extent);
            const Vec2 p = placement->position + offset;
            if (in_bounds(field.map, p)) point = ground(field, p);
        }
        const f32 distance = glm::distance(point, player);
        if (distance >= nearest || distance > view.get<const Interactable>(e).radius) continue;
        if (distance >= 0.8f && glm::dot(field.facing, point - player) < 0.45f * distance) continue;
        target = e;
        nearest = distance;
    }
    return target;
}

StrView target_name(TargetKind kind) {
    switch (kind) {
    case TargetKind::Bush:
        return "Bush";
    case TargetKind::Tree:
        return "Tree";
    case TargetKind::LockedDoor:
        return "Lock";
    case TargetKind::CrackedWall:
        return "Wall";
    case TargetKind::HeavyRock:
        return "Rock";
    case TargetKind::Switch:
        return "Switch";
    case TargetKind::Crate:
        return "Crate";
    }
    return {};
}

struct PersonalAction {
    StrView actor;
    FieldActionKind kind;
    StrView label;
    u32 sound_id;
    bool heavy_impact;
};

const PersonalAction* current_action(const SimWorld& world, const PartyRoster& roster) {
    if (roster.active.empty()) return nullptr;
    const entt::entity leader = roster.active.front();
    if (const auto* appearance = world.registry().try_get<FieldAppearance>(leader)) {
        if (appearance->character == FieldAppearance::ryu_pajamas) return nullptr;
    }
    const auto* name = world.registry().try_get<MemberName>(leader);
    if (!name || name->name == "Whelp") return nullptr;
    static constexpr auto actions = std::to_array<PersonalAction>({
        {"Ryu", FieldActionKind::Slash, "Slash", 10u, false},
        {"Nina", FieldActionKind::Glide, "Glide", 11u, false},
        {"Rei", FieldActionKind::Picklock, "Picklock", 12u, false},
        {"Garr", FieldActionKind::Push, "Push", 13u, false},
        {"Momo", FieldActionKind::Cannon, "Cannon", 14u, true},
        {"Peco", FieldActionKind::Bash, "Bash", 15u, true},
        {"Teepo", FieldActionKind::Dash, "Dash", 16u, false},
    });
    const auto* found = std::ranges::find(actions, name->name, &PersonalAction::actor);
    return found == actions.end() ? nullptr : found;
}

void emit_field_popup(Exploration& field, Str text, Vec3 world_pos, Vec4 color = gold) {
    field.popups.push_back(FieldPopup{std::move(text), world_pos, 0.0f, 0.9f, color});
}

void trigger_camera_shake(CameraRig& camera, f32 intensity, f32 duration) noexcept {
    camera.shake_intensity = std::max(camera.shake_intensity, intensity);
    camera.shake_timer = std::max(camera.shake_timer, duration);
}

entt::entity nearest_target(const SimWorld& world, const Exploration& field, Vec3 player) {
    auto view = world.registry().view<const FieldActionTarget, const FieldObject>();
    entt::entity best = entt::null;
    f32 nearest = 1.9f;
    for (const auto e : view) {
        const auto& target = view.get<const FieldActionTarget>(e);
        if (target.destroyed || (target.activated && target.kind == TargetKind::LockedDoor)) continue;
        const Vec3 delta = target.position - player;
        const f32 distance = glm::length(delta);
        if (distance < nearest && glm::dot(field.facing, delta) >= 0.4f * distance) {
            nearest = distance;
            best = e;
        }
    }
    return best;
}

void use_action(Exploration& field, SimWorld& world, const PartyRoster& roster, Vec3 player) {
    const auto* action = current_action(world, roster);
    field.message_timer = 1.5f;
    if (!action) {
        field.message = "No field action";
        return;
    }
    const auto emit_fx = [&](Vec3 pos, StrView popup_label) {
        emit_field_popup(field, Str(popup_label), pos);
        field.pending_audio.push_back({action->sound_id, 0.85f, pos, true});
        if (action->heavy_impact || action->kind == FieldActionKind::Roll) {
            trigger_camera_shake(field.camera, 0.16f, 0.22f);
            field.pending_rumble = engine::sim::RumbleRequest{0.48f, 0.28f, 100u};
        }
    };
    if (action->kind == FieldActionKind::Glide || action->kind == FieldActionKind::Dash) {
        field.burst_timer = 0.3f;
        field.burst = Vec2{field.facing.x, field.facing.z} * 7.0f;
        field.message = action->label;
        emit_fx(player, action->label);
        return;
    }
    const auto e = nearest_target(world, field, player);
    if (e == entt::null) {
        field.message = std::format("{}    /    No target", action->label);
        emit_fx(player, action->label);
        return;
    }
    auto& target = world.registry().get<FieldActionTarget>(e);
    auto next = target;
    if (!execute_field_action(world, action->kind, next, target.position - player)) {
        field.message = std::format("{} cannot use {} here", action->actor, action->label);
        return;
    }
    const Vec2 p{next.position.x, next.position.z};
    if (next.position != target.position && !walkable(field.map, p)) {
        field.message = "Path blocked";
        return;
    }
    next.position = ground(field, p);
    if (target.kind != TargetKind::Switch) {
        block(field.map, target.position, false);
        if (!next.destroyed && next.kind != TargetKind::LockedDoor) block(field.map, next.position, true);
    }
    target = next;
    world.registry().get<Transform>(e).position = next.position;
    std::vector<byte> bytes{byte{next.destroyed}};
    foundation::base::append_le(bytes, std::bit_cast<u32>(p.x));
    foundation::base::append_le(bytes, std::bit_cast<u32>(p.y));
    world.mod_saves().set(target_key(field.map, world.registry().get<FieldObject>(e)), bytes);
    field.message = std::format("{}    /    {}", action->label, target_name(target.kind));
    emit_fx(next.position, action->label);
}

u64 reward_id(const FieldObject& object) {
    if (!object.placement) return 0;
    const u64 item = object.placement->item_proto_id;
    const auto category = static_cast<u32>(item >> 32u);
    return category ? item_id(category - 1u, static_cast<u32>(item)) : item;
}

FieldEvent interact(Exploration& field, SimWorld& world, Vec3 player, Inventory& inventory, const ItemCatalog* items,
                    const SceneDispatch* dispatch) {
    // SCENA03..06 cell interact triggers via native EnTT FieldTrigger components.
    if (field.story.scenario && field.story.chapter == field.story.scenario && field.story.scene == 0) {
        const u32 cx = static_cast<u32>(std::max(0.f, std::floor(player.x)));
        const u32 cy = static_cast<u32>(std::max(0.f, std::floor(player.z)));
        const auto area_id = parse_area_index(field.map.area_id);
        if (area_id) {
            TriggerContext ctx{};
            ctx.flags = chapter_flag_mask(field.story, *field.story.scenario);
            ctx.leader_id = field.story.leader.value_or(0u);
            if (*field.story.scenario == 3u && *area_id == 99u && !field.story.test(0x021d, 3, 0)) {
                ctx.facing = field.facing.z < -0.5f ? 1u : 0u;
                if (const auto cell = probe_cell_triggers(world, cx, cy, ctx); cell && cell->scene != 0u) {
                    field.trigger_scene = ScenarioTarget{cell->scene, cell->sub_step};
                    return FieldEvent::Scenario;
                }
            } else if (*field.story.scenario == 4u && *area_id == 48u) {
                ctx.facing = field.facing.z > 0.5f ? 5u : 0u;
                if (const auto cell = probe_cell_triggers(world, cx, cy, ctx); cell && cell->scene != 0u) {
                    field.trigger_scene = ScenarioTarget{cell->scene, cell->sub_step};
                    return FieldEvent::Scenario;
                }
            } else if (*field.story.scenario == 6u && *area_id == 77u) {
                ctx.facing = field.facing.z < -0.5f ? 1u : 0u;
                if (const auto cell = probe_cell_triggers(world, cx, cy, ctx); cell && cell->scene != 0u) {
                    field.trigger_scene = ScenarioTarget{cell->scene, cell->sub_step};
                    return FieldEvent::Scenario;
                }
            }
        }
    }
    const entt::entity e = nearby(world, field, player);
    if (e == entt::null) return FieldEvent::None;
    const auto& action = world.registry().get<Interactable>(e);
    if (action.kind == InteractionKind::SearchSpot && action.triggered) return FieldEvent::None;
    const auto result = trigger_interaction(world, e, field.facing);
    const auto& object = world.registry().get<FieldObject>(e);
    if (object.placement && !object.placement->control_event.empty()) {
        world.events().enqueue(
            engine::sim::LuauNamedEvent{StrId{object.placement->control_event}, object.placement->control_payload});
    }
    switch (object.kind) {
    case PlacementKind::Chest: {
        const u64 item = reward_id(object);
        i64& balance = item ? inventory.items[item] : inventory.zenny;
        const i64 before = balance;
        const i64 amount = item ? std::max<i64>(1, result.popup_value) : result.popup_value;
        balance = std::min(before, std::numeric_limits<i64>::max() - amount) + amount;
        apply_caps_to_inventory(world, inventory);
        constexpr std::array opened{byte{1}};
        world.mod_saves().set(chest_key(field.map, object), opened);
        StrView reward = "Zenny";
        if (item) {
            reward = object.placement->label.empty() ? "item" : StrView{object.placement->label};
            const auto* definition = items ? items->find(item) : nullptr;
            if (definition) reward = definition->id;
        }
        field.message = std::format("Found {} {}", balance - before, reward);
        field.message_timer = 2.0f;
        emit_field_popup(field, std::format("+{} {}", balance - before, reward),
                         world.registry().get<Transform>(e).position, jade);
        // Scene_RunBunyanRaid (0x801f9aa0) case 0 waits on chest flag 4 inside Bunyan's cabin.
        if (field.map.area_id == "area008" && object.placement && object.placement->id == 4 &&
            field.story.scenario == 1 && field.story.chapter == 1 && field.story.test(0x0204, 1, 0) &&
            !field.story.test(0x0206, 1, 0)) {
            field.trigger_scene = ScenarioTarget{6, 1};
            return FieldEvent::Scenario;
        }
        break;
    }
    case PlacementKind::Warp:
        if (object.placement && field.story.scenario == 1 && field.story.chapter == 1 && field.story.scene == 0) {
            if (const auto area_num = parse_area_index(field.map.area_id)) {
                // Bunyan's Cabin front door (AREA008 (50.5, 22.0)) stays locked until flag 4 is set
                // via Scene_CheckWoodsCell -> Scene_BunyanPlateBegin -> Scene_BunyanPlateRun.
                if (*area_num == 8 && !field.story.test(0x0204, 1, 0) &&
                    glm::distance(object.placement->position, Vec2{50.5f, 22.0f}) < 0.25f) {
                    TriggerContext cell_ctx{};
                    cell_ctx.facing = 7u;
                    cell_ctx.flags = chapter_flag_mask(field.story, 1u);
                    if (const auto cell = probe_cell_triggers(world, 50u, 22u, cell_ctx); cell && cell->scene != 0u) {
                        field.trigger_scene = ScenarioTarget{cell->scene, cell->sub_step};
                        return FieldEvent::Scenario;
                    }
                    field.message = "...locked!";
                    field.message_timer = 1.5f;
                    return FieldEvent::None;
                }
                const Vec2 from{player.x, player.z};
                const Vec2 pos = object.placement->position;
                const Vec2 extent = glm::max(object.placement->half_extent, Vec2{});
                const Vec2 contact = pos + glm::clamp(from - pos, -extent, extent);
                Vec2 across = contact;
                Vec2 center_from = pos;
                Vec2 center_across = pos;
                if (std::abs(from.x - pos.x) >= extent.x - 1e-4f) {
                    across.x = pos.x + std::copysign(extent.x + 0.5f, pos.x - from.x);
                    center_from.x = from.x;
                    center_across.x = across.x;
                }
                if (std::abs(from.y - pos.y) >= extent.y - 1e-4f) {
                    across.y = pos.y + std::copysign(extent.y + 0.5f, pos.y - from.y);
                    center_from.y = from.y;
                    center_across.y = across.y;
                }
                TriggerContext warp_ctx{};
                warp_ctx.flags = chapter_flag_mask(field.story, 1u);
                auto hit = probe_field_triggers(world, from, across, warp_ctx);
                if (!hit) hit = probe_field_triggers(world, center_from, center_across, warp_ctx);
                if (hit && hit->effect.blocks_step) {
                    field.trigger_pos = hit->position;
                    return FieldEvent::Scenario;
                }
            }
        }
        field.return_to_previous = object.placement && object.placement->return_to_previous;
        if (field.return_to_previous) {
            if (!can_return(dispatch)) return FieldEvent::None;
            const auto& point = dispatch->return_stack.back();
            field.destination = point.area_id;
            field.destination_position = {point.position.x, point.position.z};
        } else if (object.placement) {
            field.destination = object.placement->target_area.empty() ? std::format("area{:03}", object.value)
                                                                      : object.placement->target_area;
            field.destination_position = object.placement->destination;
        }
        return FieldEvent::Warp;
    case PlacementKind::Shop:
    case PlacementKind::Inn:
        if (object.placement && (object.value != 0u || !field.data || !field.data->is_mod_area))
            field.service_id = object.value;
        return object.kind == PlacementKind::Shop ? FieldEvent::Shop : FieldEvent::Inn;
    case PlacementKind::Camp:
        return FieldEvent::Camp;
    case PlacementKind::Master:
        return FieldEvent::Master;
    case PlacementKind::Skills:
        return FieldEvent::Skills;
    case PlacementKind::PartyStation:
        return FieldEvent::PartyStation;
    case PlacementKind::BattleSpawner:
        field.spawner_mode = object.placement ? object.placement->spawner_mode : Str{};
        field.service_id = object.value;
        return FieldEvent::BattleSpawner;
    case PlacementKind::BossSpawner:
        field.spawner_mode = object.placement ? object.placement->spawner_mode : Str{};
        field.service_id = object.value;
        return FieldEvent::BossSpawner;
    case PlacementKind::ActivityPortal:
        field.target_activity = object.placement ? object.placement->target_activity : Str{};
        field.service_id = object.value ? Opt<u32>{object.value} : std::nullopt;
        return FieldEvent::ActivityPortal;
    case PlacementKind::ChapterPortal:
        field.target_chapter = object.placement ? object.placement->target_chapter : std::nullopt;
        field.target_sequence = object.placement ? object.placement->target_sequence : 0u;
        return FieldEvent::ChapterPortal;
    case PlacementKind::Gene: {
        const auto* line = object.placement->line(field.story, *field.data, false);
        if (!line || !line->system_message) break;
        field.message_index = *line->system_message;
        const auto* callback = object.placement->line(field.story, *field.data, true);
        field.gene = callback && callback->scene_object ? Opt<u32>{object.value} : std::nullopt;
        return FieldEvent::Gene;
    }
    case PlacementKind::Actor:
        if (!object.message_index && !object.action_index) break;
        if (auto* loc = world.registry().try_get<ActorLocomotion>(e)) {
            const Vec3 npc_pos = world.registry().get<Transform>(e).position;
            const Vec2 to_player{player.x - npc_pos.x, player.z - npc_pos.z};
            if (glm::dot(to_player, to_player) > 1e-4f) {
                loc->yaw_rad = std::atan2(to_player.x, to_player.y);
                loc->facing_override = true;
            }
        }
        field.action_index = object.action_index;
        field.message_index = object.message_index.value_or(field.data->messages.size());
        return FieldEvent::Talk;
    default:
        break;
    }
    return FieldEvent::None;
}

Vec2 select_arrival(const AreaDef& map, const FieldMap& data, Span<const Vec2> cells, Opt<Vec2> requested) {
    if (cells.empty()) return center(map, static_cast<usize>(map.height / 2) * map.width + map.width / 2);
    if (!requested || !in_bounds(map, *requested)) return arrival(map, cells, data.colors);
    if (walkable(map, *requested)) return *requested;

    // Scripted landings can sit on trigger cells. Step onto the nearest ordinary floor, even on a separate island.
    Vec2 nearest = cells.front();
    f32 distance = glm::distance(nearest, *requested);
    for (usize i = 0; i < map.walkmesh_cells.size(); ++i) {
        if (map.walkmesh_cells[i] != 0u) continue;
        const Vec2 p = center(map, i);
        const f32 delta = glm::distance(p, *requested);
        if (delta < distance) {
            nearest = p;
            distance = delta;
        }
    }
    return nearest;
}

void sync_follower_motion(Exploration& field, const SimWorld& world, const PartyRoster& roster, bool reset) {
    field.follower_motion.resize(roster.active.size());
    for (usize i = 0; i < roster.active.size(); ++i) {
        const auto* tr = world.registry().try_get<Transform>(roster.active[i]);
        if (!tr) continue;
        auto& fm = field.follower_motion[i];
        if (reset) {
            fm.prev_pos = tr->position;
            fm.facing = {field.facing.x, field.facing.z};
            fm.stride = 0.0f;
            fm.moving = false;
            continue;
        }
        const Vec2 delta{tr->position.x - fm.prev_pos.x, tr->position.z - fm.prev_pos.z};
        const f32 dist = glm::length(delta);
        if (dist > 1e-3f) {
            fm.facing = delta / dist;
            fm.stride += dist * 6.5f;
            fm.moving = true;
        } else {
            fm.moving = false;
        }
        fm.prev_pos = tr->position;
    }
}

void trigger_hazard_damage(Exploration& field, SimWorld& world, const PartyRoster& roster, Vec3 player_pos) {
    field.hazard_cooldown = 0.45f;
    ++field.hazard_hits;
    i64 leader_damage = 0;
    for (usize i = 0; i < roster.active.size(); ++i) {
        auto* stats = world.registry().try_get<ActorStats>(roster.active[i]);
        if (!stats || stats->max_hp <= 0) continue;
        const i64 dmg = std::max<i64>(1, stats->max_hp / 10);
        const i64 next_hp = std::max<i64>(1, stats->hp - dmg);
        const i64 dealt = std::max<i64>(0, stats->hp - next_hp);
        stats->hp = next_hp;
        if (i == 0u) leader_damage = dealt > 0 ? dealt : dmg;
    }
    if (auto* fx = world.registry().ctx().find<ScreenEffectState>()) {
        fx->trigger_flash({0.95f, 0.28f, 0.08f, 1.0f}, 0.48f, 3.2f, engine::sim::BlendMode::Additive);
    }
    field.pending_rumble = engine::sim::RumbleRequest{0.45f, 0.25f, 95u};
    field.pending_audio.push_back({18u, 0.9f, player_pos, true});
    trigger_camera_shake(field.camera, 0.14f, 0.20f);
    emit_field_popup(field, std::format("-{}", std::max<i64>(1, leader_damage)), player_pos + Vec3{0.0f, 0.45f, 0.0f},
                     Vec4{1.0f, 0.35f, 0.20f, 1.0f});
}

f32 compute_zone_danger_rate(const FieldMap& data, Vec2 pos) noexcept {
    if (data.safe_zone || data.formations.empty()) return 0.0f;
    constexpr f32 kDefaultRate = 1.0f / 28.0f;
    const bool has_explicit_rates =
        std::ranges::any_of(data.music_zones, [](const MusicZone& z) { return z.encounter_rate > 0u; });
    if (!has_explicit_rates) return kDefaultRate;
    const MusicZone* zone = data.zone(pos);
    if (!zone) return kDefaultRate;
    if (zone->encounter_rate == 0u) return 0.0f;
    const f32 scaled = kDefaultRate * (static_cast<f32>(zone->encounter_rate) / 2.0f);
    return std::clamp(scaled, 1.0f / 56.0f, 1.0f / 10.0f);
}

struct Projection {
    Vec3 origin;
    Vec2 down;
    Vec2 right;
    f32 pitch;
    f32 elevation;
    f32 dx;
    f32 dy;

    [[nodiscard]] Vec2 project(Vec3 p) const {
        const Vec2 delta{p.x - origin.x, p.z - origin.z};
        return {0.5f + glm::dot(right, delta) * dx,
                0.52f + (glm::dot(down, delta) * pitch - (p.y - origin.y) * elevation) * dy};
    }
};

// The formation has a fixed screen footprint. Place it on the closest stretch
// of textured floor that can hold both sides, even at a doorway or a cliff.
void frame_battle(const Exploration& field, Projection& camera) {
    camera.dx *= 1.65f;
    camera.dy *= 1.65f;
    const Vec2 origin{camera.origin.x, camera.origin.z};
    if (field.battle_anchor.valid && glm::distance(origin, field.battle_anchor.query_xz) < 0.5f &&
        std::abs(field.battle_anchor.yaw_rad - field.camera.yaw_rad) < 0.01f &&
        std::abs(field.battle_anchor.dx - camera.dx) < 1e-3f) {
        camera.origin = field.battle_anchor.origin;
        return;
    }
    const i32 min_x = std::max<i32>(0, static_cast<i32>(std::floor(origin.x - 10.0f)));
    const i32 max_x = std::min<i32>(static_cast<i32>(field.map.width), static_cast<i32>(std::ceil(origin.x + 10.0f)));
    const i32 min_z = std::max<i32>(0, static_cast<i32>(std::floor(origin.y - 10.0f)));
    const i32 max_z = std::min<i32>(static_cast<i32>(field.map.height), static_cast<i32>(std::ceil(origin.y + 10.0f)));
    auto best = std::numeric_limits<f32>::lowest();
    constexpr u32 rows = 5;
    constexpr u32 columns = 11;
    Vec3 best_origin = camera.origin;
    for (i32 z = min_z; z < max_z; ++z) {
        for (i32 x = min_x; x < max_x; ++x) {
            const usize i = static_cast<usize>(z) * field.map.width + static_cast<usize>(x);
            if (i >= field.terrain.size() || !field.terrain[i].texture) continue;
            const auto candidate = center(field.map, i);
            const auto delta = candidate - origin;
            const f32 distance = glm::dot(delta, delta);
            if (distance > 100.0f) continue;
            f32 score = -0.5f * distance;
            for (u32 row = 0; row < rows; ++row) {
                const auto back = (static_cast<f32>(row) * .096f - .22f) / (camera.pitch * camera.dy);
                for (u32 col = 0; col < columns; ++col) {
                    const auto across = (static_cast<f32>(col) * .09f - .45f) / camera.dx;
                    const auto sample = candidate + back * camera.down + across * camera.right;
                    if (!in_bounds(field.map, sample)) continue;
                    const auto slot = static_cast<usize>(sample.y) * field.map.width + static_cast<usize>(sample.x);
                    const auto& tile = field.terrain[slot];
                    if (tile.texture && tile.tint != Vec4{0, 0, 0, 1}) score += row == 3 ? 5.0f : 1.0f;
                }
            }
            if (score > best) {
                best = score;
                best_origin = ground(field, candidate);
            }
        }
    }
    camera.origin = best_origin;
    field.battle_anchor = BattleAnchorCache{true, origin, field.camera.yaw_rad, camera.dx, best_origin};
}

// Bias the view toward nearby scenery when an arrival or doorway is at a map edge.
// Weighting by distance keeps the offset continuous as the player crosses a tile.
void frame_floor(const Exploration& field, Projection& camera, bool background) {
    if (!field.atlas.width || field.terrain.empty() || camera.pitch < .001f) return;
    const Vec2 origin{camera.origin.x, camera.origin.z};
    constexpr f32 radius = 7;
    const Vec2 bounds{field.map.width, field.map.height};
    const auto lo = glm::clamp(glm::floor(origin - radius), Vec2{0}, bounds);
    const auto hi = glm::clamp(glm::ceil(origin + radius), Vec2{0}, bounds);
    Vec2 moment{};
    f32 mass = 0;
    for (u32 z = static_cast<u32>(lo.y); z < static_cast<u32>(hi.y); ++z) {
        for (u32 x = static_cast<u32>(lo.x); x < static_cast<u32>(hi.x); ++x) {
            const auto idx = static_cast<usize>(z) * field.map.width + x;
            const auto& tile = field.terrain[idx];
            if (!tile.texture || tile.tint == Vec4{0, 0, 0, 1}) continue;
            const auto delta = center(field.map, idx) - origin;
            const auto weight = std::max(0.0f, 1 - glm::dot(delta, delta) / (radius * radius));
            moment += delta * weight;
            mass += weight;
        }
    }
    if (mass <= 0) return;
    const auto offset = 2.0f * moment / mass;
    const auto horizontal = std::clamp(glm::dot(camera.right, offset) * camera.dx, -.245f, .245f);
    const auto vertical = std::clamp(glm::dot(camera.down, offset) * camera.dy * camera.pitch, -.2f, .19f);
    const auto shift = camera.right * (horizontal / camera.dx) + camera.down * (vertical / (camera.dy * camera.pitch));
    camera.origin.x += shift.x;
    camera.origin.z += shift.y;
    if (background) frame_battle(field, camera);
}

} // namespace

bool enter_field(Exploration& field, SimWorld& world, FieldArea& area, const PartyRoster& roster, const FieldMap& data,
                 bool restore_position, Opt<Vec2> destination, const FieldStory& story, const SceneDispatch* dispatch) {
    const usize count = static_cast<usize>(data.width) * data.height;
    if (count == 0 || data.tiles.size() != count) return false;
    field.map = AreaDef{data.area_id, data.width, data.height, {}, data.tiles};
    field.data = &data;
    field.atlas = {0, 0, 0, 0, data.atlas_width, data.atlas_height, {}, 0, data.atlas};
    field.terrain.resize(count);
    for (usize i = 0; i < count; ++i) {
        auto& tile = field.terrain[i];
        tile.corners = i < data.corner_heights.size() ? data.corner_heights[i] : std::array<f32, 4>{};
        tile.texture = i < data.grid.size() ? data.grid[i] : 0u;
        const u32 color = i < data.colors.size() ? data.colors[i] : 0xffffffu;
        tile.tint = Vec4{color & 255u, (color >> 8u) & 255u, (color >> 16u) & 255u, 255u} / 255.0f;
    }
    apply_cell_patches(field, story, story.room.value_or(0u));
    const auto entry = reachable_cells(field.map, data);
    field.preview = entry.largest.empty();
    const Vec2 spawn = select_arrival(field.map, data, entry.largest, destination ? destination : entry.entrance);
    const Vec2 saved{area.player_pos.x, area.player_pos.z};
    const Opt<f32> saved_yaw = restore_position ? area.camera_yaw : std::nullopt;
    const Opt<f32> saved_distance = restore_position ? area.camera_distance : std::nullopt;
    const Vec3 saved_facing = restore_position ? area.facing : Vec3{0.0f, 0.0f, 1.0f};
    const Vec3 player = ground(field, restore_position && walkable(field.map, saved) ? saved : spawn);
    area = FieldArea{data.area_id, data.width, data.height, player, saved_yaw, saved_distance, saved_facing};
    field.origin = spawn;
    field.return_to_previous = false;
    field.destination.clear();
    field.service_id.reset();
    field.target_activity.clear();
    field.target_chapter.reset();
    field.target_sequence = 0u;
    field.spawner_mode.clear();
    field.fired_mod_triggers.assign(data.mod_triggers.size(), 0u);
    field.mod_trigger_warp = false;
    field.action_index.reset();
    field.trigger_x.reset();
    field.trigger_pos.reset();
    field.trigger_scene.reset();
    field.message.clear();
    field.popups.clear();
    field.pending_audio.clear();
    field.pending_rumble.reset();
    field.ladder = {};
    field.jump = {};
    field.on_lifted_layer = false;
    field.hazard_cooldown = 0.0f;
    field.hazard_hits = 0u;
    field.battle_anchor = {};
    field.facing = glm::length(saved_facing) > 0.1f ? glm::normalize(saved_facing) : Vec3{0.0f, 0.0f, 1.0f};
    populate(world, field, player, roster, story, dispatch, true);
    field.trail.breadcrumbs.clear();
    field.trail.spacing_steps = 5;
    const usize needed_crumbs = std::max<usize>(1u, roster.active.size() * field.trail.spacing_steps);
    field.trail.max_breadcrumbs = std::max<usize>(needed_crumbs, 64u);
    Vec2 back_dir{-field.facing.x, -field.facing.z};
    const f32 back_len = glm::length(back_dir);
    back_dir = back_len > 1e-4f ? (back_dir / back_len) : Vec2{0.0f, -1.0f};
    std::vector<Vec3> seeded(needed_crumbs, player);
    Vec2 cur{player.x, player.z};
    for (usize s = 1; s < needed_crumbs; ++s) {
        const Vec2 cand = cur + back_dir * 0.15f;
        if (can_step(field, cur, cand)) cur = cand;
        seeded[s] = ground(field, cur);
    }
    for (usize s = needed_crumbs; s-- > 0;) {
        record_leader_breadcrumb(field.trail, seeded[s]);
    }
    for (const entt::entity e : roster.active) {
        world.registry().emplace_or_replace<Transform>(e, Transform{player});
    }
    update_follower_chain(world, roster, field.trail);
    for (const entt::entity e : roster.active) {
        const Vec3 pos = world.registry().get<Transform>(e).position;
        world.registry().emplace_or_replace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{pos});
        world.registry().emplace_or_replace<engine::sim::Teleported>(e);
    }
    sync_follower_motion(field, world, roster, true);
    // Tiny rooms occupy a small island of a shared map. Frame the local floor at entry,
    // keeping the scale steady while walking around its edges.
    usize visible = 0;
    for (usize i = 0; i < field.terrain.size(); ++i) {
        if (field.terrain[i].tint == Vec4{0, 0, 0, 1}) continue;
        if (glm::distance(center(field.map, i), Vec2{player.x, player.z}) <= 7.0f) ++visible;
    }
    if (saved_distance && std::isfinite(*saved_distance)) {
        field.camera.distance = std::clamp(*saved_distance, 4.0f, 30.0f);
    } else {
        field.camera.distance = CameraRig{}.distance;
        if (visible != 0) field.camera.distance *= std::clamp(std::sqrt(static_cast<f32>(visible) / 80.0f), 0.5f, 1.0f);
    }
    field.camera.encounter_zoom = false;
    field.camera.yaw_rad = saved_yaw && std::isfinite(*saved_yaw) ? *saved_yaw : -std::numbers::pi_v<f32> * 0.75f;
    area.camera_yaw = field.camera.yaw_rad;
    area.camera_distance = field.camera.distance;
    area.facing = field.facing;
    step_camera_rig(field.camera, player, 0, 0, true, 0);
    if (field.atlas.width && !field.terrain.empty()) {
        const auto view = compute_camera_framing(world, field.camera, ViewportRect{1280u, 720u}, 1.0f);
        const Vec2 down = down_axis(field.camera);
        Projection pre{player,
                       down,
                       {down.y, -down.x},
                       std::sin(field.camera.pitch_rad),
                       std::cos(field.camera.pitch_rad),
                       1.0f / view.visible_world_width,
                       1.0f / view.visible_world_height};
        frame_floor(field, pre, true);
    }
    field.encounters = EncounterZone{StrId{data.area_id}, compute_zone_danger_rate(data, {player.x, player.z}), 0, {}};
    if (!data.safe_zone && !data.formations.empty()) field.encounters.formations.push_back("local"_id);
    field.walking = false;
    field.burst_timer = 0;
    field.message_timer = 0;
    return true;
}

FieldEvent step_field(Exploration& field, SimWorld& world, FieldArea& area, PartyRoster& roster, Inventory& inventory,
                      const InputSnapshot& input, f32 dt, const ItemCatalog* items, const FieldStory& story,
                      const SceneDispatch* dispatch) {
    if (field.data) populate(world, field, area.player_pos, roster, story, dispatch);
    for (const entt::entity e : roster.active) {
        if (const auto* tr = world.registry().try_get<Transform>(e)) {
            world.registry().emplace_or_replace<engine::sim::PrevTransform>(e,
                                                                            engine::sim::PrevTransform{tr->position});
            world.registry().remove<engine::sim::Teleported>(e);
        }
    }
    const bool confirm = (input.pressed_mask & engine::sim::HostInputConfirm) != 0u;
    if ((input.pressed_mask & engine::sim::HostInputNext) != 0u) field.camera.yaw_rad -= std::numbers::pi_v<f32> * 0.5f;
    if ((input.pressed_mask & engine::sim::HostInputPrevious) != 0u)
        field.camera.yaw_rad += std::numbers::pi_v<f32> * 0.5f;
    if (field.preview) return confirm ? FieldEvent::Warp : FieldEvent::None;
    if (!std::isfinite(dt) || dt < 0) return FieldEvent::None;
    field.message_timer -= dt;
    if (field.hazard_cooldown > 0.0f) field.hazard_cooldown = std::max(0.0f, field.hazard_cooldown - dt);
    for (auto& popup : field.popups) popup.timer += dt;
    std::erase_if(field.popups, [](const FieldPopup& p) { return p.timer >= p.duration; });
    step_actor_locomotion(world, dt, &field.map);
    const Vec2 axis = move_axis(input, field.camera);
    if (axis != Vec2{}) field.facing = {axis.x, 0, axis.y};
    if (input.pressed_mask & engine::sim::HostInputLeader) {
        field.burst_timer = 0;
        field.message_timer = 1.5f;
        const bool locked = field.story.scene != 0u;
        if (!party_can_switch_leader(roster, field.ladder.active, field.jump.active, locked)) {
            field.message = roster.active.size() <= 1u ? "No other active member" : "Cannot switch leader right now";
        } else if (!switch_party_leader(roster, 1)) {
            field.message = "No other active member";
        } else {
            const auto* name = world.registry().try_get<MemberName>(roster.active.front());
            if (field.data) populate(world, field, area.player_pos, roster, story, dispatch);
            for (const entt::entity e : roster.active) {
                if (const auto* tr = world.registry().try_get<Transform>(e)) {
                    world.registry().emplace_or_replace<engine::sim::PrevTransform>(
                        e, engine::sim::PrevTransform{tr->position});
                    world.registry().remove<engine::sim::Teleported>(e);
                }
            }
            sync_follower_motion(field, world, roster, true);
            field.message = name ? std::format("Leader    /    {}", name->display()) : "Leader changed";
        }
    }
    if ((input.pressed_mask & engine::sim::HostInputAction) && !field.ladder.active && !field.jump.active) {
        use_action(field, world, roster, area.player_pos);
    }
    if (field.jump.active) {
        field.jump.progress += dt / std::max(0.05f, field.jump.duration);
        const f32 t = std::min(1.0f, field.jump.progress);
        const Vec3 prev = area.player_pos;
        Vec3 pos = glm::mix(field.jump.from, field.jump.to, t);
        pos.y += 4.0f * field.jump.arc_height * t * (1.0f - t);
        area.player_pos = t >= 1.0f ? field.jump.to : pos;
        if (t >= 1.0f) field.jump.active = false;
        field.walking = true;
        field.stride += glm::distance(prev, area.player_pos) * 6.5f;
        if (!roster.active.empty()) {
            if (field.trail.breadcrumbs.empty() ||
                glm::distance(area.player_pos, field.trail.breadcrumbs.front()) > 0.15f)
                record_leader_breadcrumb(field.trail, area.player_pos);
            world.registry().emplace_or_replace<Transform>(roster.active.front(), Transform{area.player_pos});
            field.trail.max_breadcrumbs = std::max<usize>(field.trail.spacing_steps * roster.active.size(), 64u);
            update_follower_chain(world, roster, field.trail);
            sync_follower_motion(field, world, roster, false);
        }
        area.camera_yaw = field.camera.yaw_rad;
        area.camera_distance = field.camera.distance;
        area.facing = field.facing;
        step_camera_rig(field.camera, area.player_pos, 0, 0, false, dt);
        return FieldEvent::None;
    }
    if (field.ladder.active) {
        field.ladder.progress += dt / std::max(0.05f, field.ladder.duration);
        const f32 t = std::min(1.0f, field.ladder.progress);
        const Vec3 prev = area.player_pos;
        area.player_pos = glm::mix(field.ladder.from, field.ladder.to, t);
        if (t >= 1.0f) field.ladder.active = false;
        field.walking = true;
        field.stride += glm::distance(prev, area.player_pos) * 6.5f;
        if (!roster.active.empty()) {
            if (field.trail.breadcrumbs.empty() ||
                glm::distance(area.player_pos, field.trail.breadcrumbs.front()) > 0.15f)
                record_leader_breadcrumb(field.trail, area.player_pos);
            world.registry().emplace_or_replace<Transform>(roster.active.front(), Transform{area.player_pos});
            field.trail.max_breadcrumbs = std::max<usize>(field.trail.spacing_steps * roster.active.size(), 64u);
            update_follower_chain(world, roster, field.trail);
            sync_follower_motion(field, world, roster, false);
        }
        area.camera_yaw = field.camera.yaw_rad;
        area.camera_distance = field.camera.distance;
        area.facing = field.facing;
        step_camera_rig(field.camera, area.player_pos, 0, 0, false, dt);
        return FieldEvent::None;
    }
    const f32 burst = std::min(field.burst_timer, dt);
    field.burst_timer -= burst;
    const Vec2 motion = burst > 0 ? field.burst * burst : axis * (3.5f * dt);
    const f32 distance = move_player(field, world, roster, area.player_pos, motion);
    sync_follower_motion(field, world, roster, false);
    field.walking = distance > 0 || field.ladder.active || field.jump.active;
    if (field.walking && field.data && !field.data->music_zones.empty())
        populate(world, field, area.player_pos, roster, story, dispatch);
    if (distance > 0.0f && field.hazard_cooldown <= 0.0f &&
        in_bounds(field.map, {area.player_pos.x, area.player_pos.z})) {
        const usize cell_idx =
            static_cast<usize>(area.player_pos.z) * field.map.width + static_cast<usize>(area.player_pos.x);
        if (has_flag(cell_flags_at(field, cell_idx), CellFlags::Hazard)) {
            trigger_hazard_damage(field, world, roster, area.player_pos);
        }
    }
    field.stride += distance * 6.5f;
    area.camera_yaw = field.camera.yaw_rad;
    area.camera_distance = field.camera.distance;
    area.facing = field.facing;
    step_camera_rig(field.camera, area.player_pos, 0, 0, false, dt);
    if (field.mod_trigger_warp) {
        field.mod_trigger_warp = false;
        return FieldEvent::Warp;
    }
    if (field.trigger_x || field.trigger_pos || field.trigger_scene) return FieldEvent::Scenario;
    if (confirm) return interact(field, world, area.player_pos, inventory, items, dispatch);
    if (field.data) {
        const f32 base_rate = compute_zone_danger_rate(*field.data, {area.player_pos.x, area.player_pos.z});
        field.encounters.danger_per_step = base_rate * encounter_equipment_multiplier(world, roster, items);
    }
    const auto roll = step_encounter_danger(world, field.encounters, field.rng, distance);
    return roll.triggered ? FieldEvent::Battle : FieldEvent::None;
}

namespace {

// Depth along the viewing axis keeps cliffs, roofs and floors together on camera turns.
void project_face(engine::core::ArenaVec<FieldSurface>& visible, const Projection& camera, const MapQuad& face,
                  Vec4 tint) {
    std::array<Vec2, 4> points;
    Vec3 center_point{};
    Vec2 lo{1};
    Vec2 hi{0};
    for (usize i = 0; i < points.size(); ++i) {
        const auto vertex = face.vertices[i];
        points[i] = camera.project(vertex);
        center_point += vertex;
        lo = glm::min(lo, points[i]);
        hi = glm::max(hi, points[i]);
    }
    if (lo.x >= 1 || lo.y >= 1 || hi.x <= 0 || hi.y <= 0) return;
    const auto depth =
        glm::dot(camera.down, Vec2{center_point.x, center_point.z}) * camera.elevation + center_point.y * camera.pitch;
    visible.push_back({points, tint, depth, face.texture, quad_blend_mode(face)});
}

bool animation_enabled(const FieldStory& story, const TileAnimation& clip) noexcept {
    switch (clip.gate_kind) {
    case TileAnimGate::Always:
        return true;
    case TileAnimGate::Disabled:
        return false;
    case TileAnimGate::LocalFlag:
        return story.test(clip.gate_flag, clip.gate_bank, 0) != clip.gate_negated;
    }
    return false;
}

void animate_tiles(const Exploration& field, engine::core::ArenaVec<FieldSurface>& visible,
                   engine::core::VirtualArena& scratch, u32 capacity, f64 elapsed_seconds, RenderFrameOutput& frame) {
    if (!field.data || field.data->animations.empty()) return;
    auto slots = scratch.alloc_span<u32>(capacity);
    if (slots.empty()) return;
    std::ranges::fill(slots, 0u);
    u32 active = 0;
    const f64 clamped_sec = std::max(0.0, elapsed_seconds);
    for (const auto& clip : field.data->animations) {
        if (!clip.period || clip.slot >= capacity || !animation_enabled(field.story, clip)) continue;
        const u64 step = static_cast<u64>(std::floor(clamped_sec * static_cast<f64>(clip.frame_rate_hz) + 1e-6));
        const u64 phase = step % clip.period;
        for (const auto& [last, slot] : clip.frames) {
            if (phase > last) continue;
            if (slot < capacity) slots[clip.slot] = slot;
            ++active;
            break;
        }
    }
    for (auto& surface : visible) {
        if (const auto slot = slots[surface.texture]) surface.texture = slot;
    }
    frame.counters.emplace_back("animations", active);
}

void draw_terrain(const Exploration& field, const Projection& camera, RenderFrameOutput& frame, f64 elapsed_seconds) {
    frame.clear_color = field.data ? field.data->clear_color : Vec4{0.049f, 0.098f, 0.187f, 1.0f};
    const u32 columns = field.atlas.width / 16u;
    const auto capacity = columns * (field.atlas.height / 16u);
    u32 atlas = 0;
    if (capacity) {
        frame.images.push_back(field.atlas);
        atlas = static_cast<u32>(frame.images.size());
    }
    auto scratch = engine::core::acquire_scratch();
    engine::core::ArenaMemoryResource mr(scratch.arena());
    engine::core::ArenaVec<FieldSurface> visible(&mr);
    visible.reserve(field.terrain.size() + (field.data ? field.data->geometry.size() : 0u));
    for (u32 z = 0; z < field.map.height; ++z) {
        for (u32 x = 0; x < field.map.width; ++x) {
            const usize index = static_cast<usize>(z) * field.map.width + x;
            const auto& tile = field.terrain[index];
            if (atlas && (!tile.texture || tile.texture >= capacity)) continue;
            const auto& h = tile.corners;
            const MapQuad floor{
                {Vec3{x, h[0], z}, Vec3{x + 1, h[1], z}, Vec3{x, h[2], z + 1}, Vec3{x + 1, h[3], z + 1}}, tile.texture};
            project_face(visible, camera, floor, atlas ? Vec4{1} : tile.tint);
        }
    }
    const auto floors = visible.size();
    if (field.data && atlas) {
        const u32 room = field.story.room.value_or(0u);
        for (const auto& face : field.data->geometry) {
            if (!face.texture || face.texture >= capacity) continue;
            if (!gate_active(field.story, face.gate, field.data->initial_chapter, room)) continue;
            project_face(visible, camera, face, Vec4{1});
        }
    }
    frame.counters.emplace_back("geometry", visible.size() - floors);
    if (atlas) animate_tiles(field, visible, scratch.arena(), capacity, elapsed_seconds, frame);
    std::ranges::stable_sort(visible, {}, &FieldSurface::depth);
    if (!atlas) return;
    frame.triangles.reserve(frame.triangles.size() + visible.size() * 2u);
    for (const auto& surface : visible) {
        const auto& [a, b, c, d] = surface.corners;
        const Vec2 uv{16 * (surface.texture % columns), 16 * (surface.texture / columns)};
        constexpr Vec2 u{16, 0};
        constexpr Vec2 v{0, 16};
        frame.triangles.push_back({a, b, c, surface.tint, 1, atlas, uv, uv + u, uv + v, surface.blend});
        frame.triangles.push_back({b, d, c, surface.tint, 1, atlas, uv + u, uv + u + v, uv + v, surface.blend});
    }
}

void shadow(RenderFrameOutput& frame, Vec2 p, f32 dx, f32 dy) {
    constexpr Vec4 color{0.04f, 0.052f, 0.13f, 0.56f};
    const Vec2 a{dx * 0.5f, 0};
    const Vec2 b{0, dy * 0.19f};
    triangle(frame, p - a, p - b, p + a, color, 2);
    triangle(frame, p + a, p + b, p - a, color, 2);
}

void field_label(RenderFrameOutput& frame, Vec2 p, const Projection& camera, StrView name, Vec4 tint) {
    const f32 width = (0.32f + 0.195f * static_cast<f32>(name.size())) * camera.dx;
    const Vec2 start = p - Vec2{width * 0.5f, 0.48f * camera.dy};
    rect(frame, start.x, start.y, width, camera.dy * 0.46f, ink, 3);
    label(frame, start.x + 0.16f * camera.dx, start.y + 0.05f * camera.dy, camera.dy * 0.31f, name, tint, 4);
}

void draw_objects(const Exploration& field, const SimWorld& world, const Projection& camera, RenderFrameOutput& frame) {
    const auto& registry = world.registry();
    auto props = registry.view<const Transform, const FieldObject>();
    for (const auto e : props) {
        const auto& object = props.get<const FieldObject>(e);
        const Vec2 p = camera.project(props.get<const Transform>(e).position);
        const auto* target = registry.try_get<FieldActionTarget>(e);
        if (target && target->destroyed) continue;
        if (target && (!object.placement || !object.placement->image.width)) {
            field_label(frame, p, camera, target_name(target->kind), target->activated ? jade : gold);
            continue;
        }
        const auto* action = registry.try_get<Interactable>(e);
        const auto* art = object.placement;
        if (!art) {
            const auto& samples = field.data->placements;
            const auto sample = std::ranges::find(samples, object.kind, &Placement::kind);
            if (sample == samples.end()) {
                const bool empty = action && object.kind == PlacementKind::Chest && action->triggered;
                field_label(frame, p, camera, empty ? "Empty" : object_name(object.kind), jade);
                continue;
            }
            art = &*sample;
        }
        // Some rewards vanish when collected. Chests that stay in place have a second pose.
        const bool opened = (action && object.kind == PlacementKind::Chest && action->triggered) ||
                            (target && target->activated && art->opened.width);
        const auto& route = registry.get<ActorLocomotion>(e);
        const bool moving = route.mode != LocomotionMode::Idle && route.pause_remaining <= 0.0f;
        const auto* pose = moving && !opened ? art->motion.sample_at(route.timer) : nullptr;
        const auto& still = opened ? art->opened : art->image;
        const auto& sprite = pose ? *pose : still;
        if (sprite.width == 0 || sprite.height == 0) {
            if (opened) continue;
            if (art->sprite >= 0x10000u && !frame.sprites.empty()) {
                Opt<u32> slot;
                switch (art->sprite & 0xffffu) {
                case 0:
                    slot = 0;
                    break;
                case 1:
                    slot = 1;
                    break;
                case 2:
                    slot = 6;
                    break;
                case 3:
                    slot = 3;
                    break;
                case 4:
                    slot = 2;
                    break;
                case 5:
                    slot = 4;
                    break;
                case 6:
                    slot = 5;
                    break;
                default:
                    break;
                }
                if (slot) {
                    shadow(frame, p, camera.dx, camera.dy);
                    draw_actor(frame, p, 1.52f * camera.dy, camera.dy / camera.dx, *slot, art->facing_left, 3, 0.0f);
                    continue;
                }
            }
            if (action && !object.placement)
                field_label(frame, p, camera, object_name(object.kind), jade);
            else if (field.data && field.data->is_mod_area && object.placement && !object.placement->label.empty())
                field_label(frame, p, camera, object.placement->label, gold);
            continue;
        }
        const f32 height = static_cast<f32>(sprite.height) * camera.dy / 32.0f;
        const f32 half_width = static_cast<f32>(sprite.width) * camera.dx / 64.0f;
        if (p.y < 0 || p.y - height > 1 || p.x + half_width < 0 || p.x - half_width > 1) continue;
        if (object.kind == PlacementKind::Actor) shadow(frame, p, camera.dx, camera.dy);
        const bool left = (moving || route.facing_override)
                              ? glm::dot(camera.right, Vec2{std::sin(route.yaw_rad), std::cos(route.yaw_rad)}) < 0
                              : art->facing_left;
        // Animation clips face right. The static actor images were imported facing left.
        draw_sprite(frame, sprite, p, height, camera.dy / camera.dx, pose ? !left : left, 3);
    }
}

Vec3 interpolated_pos(const entt::registry& registry, entt::entity e, f32 alpha) {
    const auto& tr = registry.get<Transform>(e);
    if (alpha < 0.999f && !registry.all_of<engine::sim::Teleported>(e)) {
        if (const auto* prev = registry.try_get<engine::sim::PrevTransform>(e)) {
            return glm::mix(prev->position, tr.position, alpha);
        }
    }
    return tr.position;
}

void draw_party(const Exploration& field, SimWorld& world, const PartyRoster& roster, const Projection& camera,
                RenderFrameOutput& frame, f32 alpha) {
    const f32 leader_stride = field.walking ? std::sin(field.stride) : 0.0f;
    const bool leader_left = glm::dot(camera.right, Vec2{field.facing.x, field.facing.z}) < 0;
    for (usize i = roster.active.size(); i-- > 0;) {
        if (i * field.trail.spacing_steps >= field.trail.breadcrumbs.size()) continue;
        const entt::entity e = roster.active[i];
        const Vec2 p = camera.project(interpolated_pos(world.registry(), e, alpha));
        const auto* name = world.registry().try_get<MemberName>(e);
        if (frame.sprites.empty()) continue;
        const auto ordinal = static_cast<u32>(i);
        const auto index = name ? actor_index(name->name, ordinal) : ordinal;
        shadow(frame, p, camera.dx, camera.dy);
        const auto* appearance = world.registry().try_get<FieldAppearance>(e);
        const bool pajamas = appearance && appearance->character == FieldAppearance::ryu_pajamas;
        const bool whelp = name && name->name == "Whelp";
        if (!i && appearance) frame.counters.emplace_back("appearance", appearance->character);
        f32 stride = leader_stride;
        bool left = leader_left;
        if (i > 0u && i < field.follower_motion.size()) {
            const auto& fm = field.follower_motion[i];
            stride = fm.moving ? std::sin(fm.stride) : 0.0f;
            left = glm::dot(camera.right, fm.facing) < 0;
        }
        usize pose = pajamas ? pajamas_pose : whelp_pose;
        if (stride < -0.5f) ++pose;
        if (stride > 0.5f) pose += 2;
        if ((pajamas || whelp) && pose < frame.sprites.size() && frame.sprites[pose].height) {
            draw_sprite(frame, frame.sprites[pose], p, 1.52f * camera.dy, camera.dy / camera.dx, whelp ? !left : left,
                        5);
        } else {
            draw_actor(frame, p, 1.52f * camera.dy, camera.dy / camera.dx, index, left, 5, stride);
        }
    }
}

void draw_popups(const Exploration& field, const Projection& camera, RenderFrameOutput& frame) {
    for (const auto& popup : field.popups) {
        const f32 frac = std::clamp(popup.timer / std::max(popup.duration, 0.05f), 0.0f, 1.0f);
        const f32 fade = frac > 0.7f ? std::clamp((1.0f - frac) / 0.3f, 0.0f, 1.0f) : 1.0f;
        const Vec2 p = camera.project(popup.world_pos + Vec3{0.0f, 0.55f + 0.65f * frac, 0.0f});
        if (p.x < 0.02f || p.x > 0.98f || p.y < 0.02f || p.y > 0.95f) continue;
        const f32 h = std::clamp(camera.dy * 0.34f, 0.024f, 0.045f);
        const f32 w = (0.14f + 0.17f * static_cast<f32>(popup.text.size())) * camera.dx;
        Vec4 bg = ink;
        bg.a *= fade * 0.85f;
        Vec4 fg = popup.color;
        fg.a *= fade;
        rect(frame, p.x - w * 0.5f, p.y - h * 1.1f, w, h * 1.35f, bg, 8);
        label(frame, p.x - w * 0.42f, p.y - h * 0.92f, h, popup.text, fg, 9);
    }
}

void draw_hud(const Exploration& field, const SimWorld& world, const FieldArea& area, const PartyRoster& roster,
              RenderFrameOutput& frame, f32 aspect) {
    const f32 unit = std::min(1.0f, aspect / 1.38f);
    const f32 w = 0.31f * unit / aspect;
    rect(frame, 0.022f, 0.03f, w, 0.102f * unit, ink, 6);
    rect(frame, 0.022f, 0.03f, w * 0.018f, 0.102f * unit, gold, 7);
    label(frame, 0.022f + w * 0.09f, 0.03f + 0.009f * unit, 0.038f * unit, area.area_id, cream, 8);
    label(
        frame, 0.022f + w * 0.09f, 0.03f + 0.055f * unit, 0.023f * unit,
        std::format("{} × {}   /   {:02.0f}, {:02.0f}", area.width, area.height, area.player_pos.x, area.player_pos.z),
        jade, 8);
    if (!roster.active.empty() && !field.preview) {
        const auto* stats = world.registry().try_get<ActorStats>(roster.active.front());
        if (stats) {
            const f32 x = 0.978f - w * 1.4f;
            rect(frame, x, 0.03f, w * 1.4f, 0.102f * unit, ink, 6);
            label(frame, x + w * 0.08f, 0.03f + 0.01f * unit, 0.031f * unit,
                  std::format("HP   {} / {}", stats->hp, stats->max_hp), cream, 8);
            label(frame, x + w * 0.08f, 0.03f + 0.055f * unit, 0.028f * unit,
                  std::format("AP   {} / {}", stats->ap, stats->max_ap), jade, 8);
        }
    }
    Str prompt;
    if (field.preview) {
        prompt = "Map preview    /    Confirm to warp";
    } else if (field.message_timer > 0) {
        prompt = field.message;
    } else if (const auto e = nearby(world, field, area.player_pos); e != entt::null) {
        const auto& interaction = world.registry().get<Interactable>(e);
        const auto& object = world.registry().get<FieldObject>(e);
        if (interaction.triggered && object.kind == PlacementKind::Chest) {
            prompt = "Empty chest";
        } else if (field.data && field.data->is_mod_area && object.placement && !object.placement->label.empty()) {
            prompt = std::format("Confirm    /    {}", object.placement->label);
        } else if (object.kind == PlacementKind::Warp && object.placement) {
            prompt = object.placement->return_to_previous
                         ? "Confirm    /    Return"
                         : std::format("Confirm    /    Warp to area{:03}", object.value);
        } else {
            prompt = std::format("Confirm    /    {}", object_name(object.kind));
        }
    }
    if (prompt.empty()) {
        const auto target = nearest_target(world, field, area.player_pos);
        const auto* action = current_action(world, roster);
        if (target == entt::null || !action) return;
        prompt = std::format("F    /    {}    /    {}", action->label,
                             target_name(world.registry().get<FieldActionTarget>(target).kind));
    }
    const f32 half = std::min(0.48f, (0.048f + static_cast<f32>(prompt.size()) * 0.0115f) * unit / aspect);
    rect(frame, 0.5f - half, 0.84f, 2 * half, 0.064f * unit, ink, 7);
    label(frame, 0.5f - half + 0.038f * unit / aspect, 0.84f + 0.013f * unit, 0.029f * unit, prompt, gold, 8);
}

} // namespace

Vec2 draw_field(const Exploration& field, SimWorld& world, const FieldArea& area, const PartyRoster& roster,
                RenderFrameOutput& frame, ViewportRect viewport, FieldView mode, f64 elapsed_seconds, f32 alpha) {
    const f32 clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
    Vec3 player_world = area.player_pos;
    if (clamped_alpha < 0.999f && !roster.active.empty() && world.registry().all_of<Transform>(roster.active.front())) {
        player_world = interpolated_pos(world.registry(), roster.active.front(), clamped_alpha);
    }
    const auto view = compute_camera_framing(world, field.camera, viewport, clamped_alpha);
    const Vec2 down = mode == FieldView::Play
                          ? Vec2{-std::sin(field.camera.visual_yaw_rad), -std::cos(field.camera.visual_yaw_rad)}
                          : down_axis(field.camera);
    Projection camera{player_world,
                      down,
                      {down.y, -down.x},
                      std::sin(field.camera.pitch_rad),
                      std::cos(field.camera.pitch_rad),
                      1.0f / view.visible_world_width,
                      1.0f / view.visible_world_height};
    if (mode == FieldView::Play && field.camera.shake_timer > 0.0f) {
        const Vec2 shake_world = camera.right * field.camera.shake_offset.x + camera.down * field.camera.shake_offset.y;
        camera.origin.x += shake_world.x;
        camera.origin.z += shake_world.y;
    }
    if (mode == FieldView::Awakening && camera.pitch > .001f) {
        // Keep both miners above the dialogue box, with the crystal between them.
        camera.dx *= .72f;
        camera.dy *= .72f;
        const auto offset = camera.down * (.21f / (camera.dy * camera.pitch)) - camera.right * (.06f / camera.dx);
        camera.origin.x += offset.x;
        camera.origin.z += offset.y;
    } else {
        frame_floor(field, camera, mode == FieldView::Background);
    }
    draw_terrain(field, camera, frame, elapsed_seconds);
    // START.EMI places the crystal on a trigger cell. The nearest walkable
    // spawn used after the cutscene is offset from the authored position.
    const auto player = camera.project(mode == FieldView::Awakening ? Vec3{99, area.player_pos.y, 12} : player_world);
    if (mode == FieldView::Background) return player;
    draw_objects(field, world, camera, frame);
    if (!field.preview && mode != FieldView::Awakening) draw_party(field, world, roster, camera, frame, clamped_alpha);
    if (mode == FieldView::Play) {
        draw_popups(field, camera, frame);
        draw_hud(field, world, area, roster, frame, view.aspect);
        const i64 deg = std::llround(field.camera.yaw_rad * (180.0f / std::numbers::pi_v<f32>));
        const u64 yaw_deg = static_cast<u64>(((deg % 360) + 360) % 360);
        const u64 elev = static_cast<u64>(std::max<i64>(0, std::llround(area.player_pos.y * 16.0f)));
        frame.counters.emplace_back("elev", elev);
        frame.counters.emplace_back("yaw_deg", yaw_deg);
        frame.counters.emplace_back("hazard_hits", field.hazard_hits);
        if (field.ladder.active) frame.counters.emplace_back("climbing", 1u);
        if (field.jump.active) frame.counters.emplace_back("jumping", 1u);
    }
    return player;
}

} // namespace bof3
