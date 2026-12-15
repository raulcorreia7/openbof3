#include "field.hpp"

#include <bof3/compat/angel_adult_factory.hpp>
#include <bof3/compat/cell.hpp>
#include <bof3/compat/dragnier_desert_myria.hpp>
#include <bof3/compat/height.hpp>
#include <bof3/compat/manor_wyndia.hpp>
#include <bof3/compat/mine.hpp>
#include <bof3/compat/sea_voyage_ship.hpp>
#include <bof3/compat/tower_contest_rhapala.hpp>
#include <bof3/compat/woods.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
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

u8 step_facing(i32 dx, i32 dy) {
    if (dx > 0) return 3u;
    if (dx < 0) return 7u;
    if (dy > 0) return 5u;
    return 1u;
}

bool step_height_blocked(const Exploration& field, i32 fx, i32 fy, i32 tx, i32 ty) {
    if (!field.data || field.data->corners.empty() || (fx == tx && fy == ty)) return false;
    const auto w = field.map.width;
    const auto h = field.map.height;
    const auto from_idx = static_cast<usize>(fy) * w + static_cast<usize>(fx);
    const auto to_idx = static_cast<usize>(ty) * w + static_cast<usize>(tx);
    if (from_idx >= field.data->codes.size() || to_idx >= field.data->codes.size()) return false;
    const u8 from_code = field.data->codes[from_idx];
    const u8 to_code = field.data->codes[to_idx];
    const i32 dx = tx - fx;
    const i32 dy = ty - fy;
    const i32 edge_x = (std::min(fx, tx) << 16) | (dx != 0 ? 0x8000 : 0);
    const i32 edge_y = (std::min(fy, ty) << 16) | (dy != 0 ? 0x8000 : 0);
    const u8 mode = step_facing(dx, dy);
    const auto step0 =
        compat::sample_area_step_height(w, h, field.data->corners, field.data->heights, edge_x, edge_y, mode, false);
    if (!step0.too_high()) return false;
    const bool has_offset =
        !field.data->heights.empty() && (field.data->heights[from_idx] != 0 || field.data->heights[to_idx] != 0);
    if (has_offset) {
        const auto step1 =
            compat::sample_area_step_height(w, h, field.data->corners, field.data->heights, edge_x, edge_y, mode, true);
        if (!step1.too_high()) return false;
    }
    // AREA_CELL_LEDGE (0x70): one-way jump-down ledge when stepping onto a lower 0x70 cell.
    if ((from_code & 0xf0u) == 0x70u && (to_code & 0xf0u) == 0x70u) {
        const auto from_h =
            compat::sample_area_height(w, h, field.data->corners, field.data->heights, fx << 16, fy << 16, false);
        const auto to_h =
            compat::sample_area_height(w, h, field.data->corners, field.data->heights, tx << 16, ty << 16, false);
        if (from_h > to_h) return false;
    }
    return true;
}

bool can_step(const Exploration& field, Vec2 from, Vec2 to) {
    if (!in_bounds(field.map, from) || !in_bounds(field.map, to)) return false;
    const i32 fx = static_cast<i32>(from.x);
    const i32 fy = static_cast<i32>(from.y);
    const i32 tx = static_cast<i32>(to.x);
    const i32 ty = static_cast<i32>(to.y);
    if (walkable(field.map, to)) return !step_height_blocked(field, fx, fy, tx, ty);
    if (!field.data) return false;
    const usize from_idx = static_cast<usize>(fy) * field.map.width + static_cast<usize>(fx);
    const usize to_idx = static_cast<usize>(ty) * field.map.width + static_cast<usize>(tx);
    if (from_idx >= field.data->codes.size() || to_idx >= field.data->codes.size() ||
        to_idx >= field.data->tiles.size())
        return false;
    if (field.map.walkmesh_cells[to_idx] != field.data->tiles[to_idx]) return false;
    if (!compat::player_split_layer_passable(field.data->codes[from_idx], field.data->codes[to_idx])) return false;
    return !step_height_blocked(field, fx, fy, tx, ty);
}

Vec3 ground(const Exploration& field, Vec2 p) {
    const auto& corners = field.terrain[static_cast<usize>(p.y) * field.map.width + static_cast<usize>(p.x)].corners;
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
            if (j >= data.codes.size() || (data.codes[j] & 0xf0u) != 0xc0u) only_thresholds = false;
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
    if (!name.empty() && (object.kind != PlacementKind::Actor || object.message_index || object.action_index)) {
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
    if (object.placement && object.placement->speed > 0 && !object.placement->waypoints.empty()) {
        route.mode = object.placement->route_loops ? LocomotionMode::Route : LocomotionMode::Walk;
        route.speed = object.placement->speed;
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
    field.map.walkmesh_cells = data.tiles;
    for (const entt::entity e : world.registry().view<FieldObject>()) world.registry().destroy(e);
    for (const Placement& actor : data.placements) {
        if (data.area_id == "dev_gym") break;
        if (actor.kind == PlacementKind::Entrance || !actor.active(story, data)) continue;
        if (actor.return_to_previous && !field.has_return) continue;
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

Vec2 down_axis(const CameraRig& camera) {
    return {std::copysign(diagonal, -std::sin(camera.yaw_rad)), std::copysign(diagonal, -std::cos(camera.yaw_rad))};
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

Opt<u32> parse_area_index(StrView area_id) {
    if (area_id.size() != 7 || !area_id.starts_with("area")) return {};
    u32 value = 0;
    for (usize i = 4; i < 7; ++i) {
        const char ch = area_id[i];
        if (ch < '0' || ch > '9') return {};
        value = value * 10u + static_cast<u32>(ch - '0');
    }
    return value;
}

u64 scene_flag_mask(const FieldStory& story, u32 chapter) {
    u64 mask = 0;
    for (u32 bit = 0; bit < 64; ++bit) {
        if (story.test(static_cast<u16>(0x0200u | bit), chapter, 0)) mask |= u64{1} << bit;
    }
    return mask;
}

bool woods_trigger_active(const compat::WoodsTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.warp_area != 0 || trigger.set_flag != 0;
}

bool manor_trigger_active(const compat::ManorTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.warp_area != 0 || trigger.set_flag != 0;
}

bool midgame_trigger_active(const compat::MidgameTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.set_flag != 0 || trigger.event_flag != 0;
}

bool timeskip_trigger_active(const compat::TimeskipTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.set_flag != 0 || trigger.message_id != 0xffffu;
}

bool sea_ship_trigger_active(const compat::SeaShipTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.set_flag != 0 || trigger.warp_area != 0;
}

bool endgame_trigger_active(const compat::EndgameTrigger& trigger) {
    return trigger.blocks_step || trigger.scene != 0 || trigger.set_flag != 0;
}

// Retail steps on a half-cell lattice, so exact half-integer guards (such as
// X == 105.5 in AREA010) must be sampled wherever a continuous step crosses them.
template <typename Eval>
auto probe_half_lattice_segment(Vec2 from, Vec2 to, Eval&& eval) -> Opt<std::pair<decltype(eval(from)), Vec2>> {
    struct Sample {
        f32 t;
        Vec2 point;
    };
    std::vector<Sample> samples;
    const auto add_axis = [&](f32 a, f32 b, bool horizontal) {
        const f32 delta = b - a;
        if (std::abs(delta) < 1e-6f) return;
        const i32 lo = static_cast<i32>(std::ceil(std::min(a, b) * 2.0f));
        const i32 hi = static_cast<i32>(std::floor(std::max(a, b) * 2.0f));
        for (i32 half = lo; half <= hi; ++half) {
            const f32 coord = static_cast<f32>(half) * 0.5f;
            const f32 t = (coord - a) / delta;
            if (t <= 0.0f || t > 1.0f) continue;
            const Vec2 point =
                horizontal ? Vec2{coord, std::lerp(from.y, to.y, t)} : Vec2{std::lerp(from.x, to.x, t), coord};
            samples.push_back({t, point});
        }
    };
    add_axis(from.x, to.x, true);
    add_axis(from.y, to.y, false);
    samples.push_back({1.0f, to});
    std::ranges::stable_sort(samples, {}, &Sample::t);
    for (const auto& sample : samples) {
        const auto trigger = eval(sample.point);
        if constexpr (std::is_same_v<decltype(trigger), const compat::WoodsTrigger>) {
            if (woods_trigger_active(trigger)) return std::pair{trigger, sample.point};
        } else if constexpr (std::is_same_v<decltype(trigger), const compat::ManorTrigger>) {
            if (manor_trigger_active(trigger)) return std::pair{trigger, sample.point};
        } else if constexpr (std::is_same_v<decltype(trigger), const compat::MidgameTrigger>) {
            if (midgame_trigger_active(trigger)) return std::pair{trigger, sample.point};
        } else if constexpr (std::is_same_v<decltype(trigger), const compat::TimeskipTrigger>) {
            if (timeskip_trigger_active(trigger)) return std::pair{trigger, sample.point};
        } else if constexpr (std::is_same_v<decltype(trigger), const compat::SeaShipTrigger>) {
            if (sea_ship_trigger_active(trigger)) return std::pair{trigger, sample.point};
        } else {
            if (endgame_trigger_active(trigger)) return std::pair{trigger, sample.point};
        }
    }
    return {};
}

Opt<std::pair<compat::WoodsTrigger, Vec2>> probe_woods_segment(u32 area, Vec2 from, Vec2 to, u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) { return compat::woods_step(area, pt.x, pt.y, flags); });
}

Opt<std::pair<compat::ManorTrigger, Vec2>> probe_manor_segment(u32 area, u32 room, u32 party_size, Vec2 from, Vec2 to,
                                                               u64 flags) {
    return probe_half_lattice_segment(
        from, to, [&](Vec2 pt) { return compat::manor_step(area, room, party_size, 0u, pt.x, pt.y, flags); });
}

Opt<std::pair<compat::ManorTrigger, Vec2>> probe_wyndia_segment(u32 area, u32 room, Vec2 from, Vec2 to, u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) {
        auto hit = compat::wyndia_step(area, room, pt.x, pt.y, flags);
        if (!manor_trigger_active(hit)) hit = compat::wyndia_arrive(area, pt.x, pt.y, flags);
        return hit;
    });
}

Opt<std::pair<compat::MidgameTrigger, Vec2>> probe_midgame_segment(u32 chapter, u32 area, Vec2 from, Vec2 to,
                                                                   u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) {
        if (chapter == 4u) return compat::tower_step(area, 1u, pt.x, pt.y, flags);
        if (chapter == 5u) return compat::contest_step(area, pt.x, pt.y, flags);
        return compat::rhapala_step(area, pt.x, pt.y, flags);
    });
}

Opt<std::pair<compat::TimeskipTrigger, Vec2>> probe_timeskip_segment(u32 chapter, u32 area, u32 room, u32 leader,
                                                                     Vec2 from, Vec2 to, u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) {
        if (chapter == 7u) {
            auto hit = compat::angel_step(area, 1u, true, pt.x, pt.y, flags);
            if (!timeskip_trigger_active(hit)) hit = compat::gisshan_arrive(area, pt.x, pt.y, flags);
            return hit;
        }
        if (chapter == 8u) {
            auto hit = compat::adult_step(area, pt.x, pt.y, flags);
            if (!timeskip_trigger_active(hit)) hit = compat::adult_arrive(area, 1u, room, pt.x, pt.y, flags);
            return hit;
        }
        return compat::factory_step(area, room, 1u, leader, pt.x, pt.y, flags);
    });
}

Opt<std::pair<compat::SeaShipTrigger, Vec2>> probe_sea_ship_segment(u32 chapter, u32 area, u32 room, Vec2 from, Vec2 to,
                                                                    u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) {
        if (chapter == 10u) {
            auto hit = compat::sea_step(area, room, 1u, true, pt.x, pt.y, flags);
            if (!sea_ship_trigger_active(hit)) hit = compat::sea_arrive(area, room, pt.x, pt.y, flags);
            return hit;
        }
        if (chapter == 11u) return compat::voyage_arrive(area, 0u, pt.x, pt.y, flags);
        auto hit = compat::ship_step(area, pt.x, pt.y, 0.f, flags);
        if (!sea_ship_trigger_active(hit)) hit = compat::ship_arrive(area, pt.x, pt.y, flags);
        return hit;
    });
}

Opt<std::pair<compat::EndgameTrigger, Vec2>> probe_endgame_segment(u32 chapter, u32 area, u32 room, u32 leader,
                                                                   Vec2 from, Vec2 to, u64 flags) {
    return probe_half_lattice_segment(from, to, [&](Vec2 pt) {
        if (chapter == 13u) {
            auto hit = compat::dragnier_step(area, room, 0u, leader, true, pt.x, pt.y, flags);
            if (!endgame_trigger_active(hit)) hit = compat::dragnier_arrive(area, room, pt.x, pt.y, flags);
            return hit;
        }
        if (chapter == 14u) {
            auto hit = compat::desert_step(area, room, false, pt.x, pt.y, flags);
            if (!endgame_trigger_active(hit)) hit = compat::desert_arrive(area, room, true, pt.x, pt.y, flags);
            return hit;
        }
        auto hit = compat::myria_step(area, room, false, pt.x, pt.y, flags);
        if (!endgame_trigger_active(hit)) hit = compat::myria_arrive(area, pt.x, pt.y, flags);
        return hit;
    });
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
    if (to_idx >= field.data->codes.size()) return false;
    const u8 to_code = field.data->codes[to_idx];
    const u8 facing = step_facing(dx, dy);
    if (!compat::ladder_accepts_facing(to_code, facing) && !compat::ladder_accepts_climb_up(to_code, facing))
        return false;
    i32 lx = tx + dx;
    i32 ly = ty + dy;
    while (lx >= 0 && ly >= 0 && static_cast<u32>(lx) < field.map.width && static_cast<u32>(ly) < field.map.height) {
        const usize idx = static_cast<usize>(ly) * field.map.width + static_cast<usize>(lx);
        if (idx >= field.data->codes.size()) return false;
        if ((field.data->codes[idx] & 0xf0u) != 0xb0u) break;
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

f32 move_player(Exploration& field, SimWorld& world, const PartyRoster& roster, Vec3& player, Vec2 motion) {
    Vec2 p{player.x, player.z};
    const auto steps = static_cast<u32>(std::ceil(glm::length(motion) / 0.2f));
    field.trigger_x.reset();
    field.trigger_pos.reset();
    field.trigger_scene.reset();
    const auto& story = field.story;
    const auto room = story.room.value_or(0);
    const bool mine = story.room && story.scenario == 0 && story.chapter == 0 && story.scene == 0 &&
                      (field.map.area_id == "area024" || field.map.area_id == "area002") && story.test(0x0205, 0, room);
    const auto area_num = parse_area_index(field.map.area_id);
    const bool woods = area_num && story.scenario == 1 && story.chapter == 1 && story.scene == 0;
    const bool manor = area_num && story.scenario == 2 && story.chapter == 2 && story.scene == 0;
    const bool wyndia = area_num && story.scenario == 3 && story.chapter == 3 && story.scene == 0;
    const bool midgame = area_num && story.scenario && story.chapter == story.scenario && story.scene == 0 &&
                         (*story.scenario >= 4u && *story.scenario <= 6u);
    const bool timeskip = area_num && story.scenario && story.chapter == story.scenario && story.scene == 0 &&
                          (*story.scenario >= 7u && *story.scenario <= 9u);
    const bool sea_ship = area_num && story.scenario && story.chapter == story.scenario && story.scene == 0 &&
                          (*story.scenario >= 10u && *story.scenario <= 12u);
    const bool endgame = area_num && story.scenario && story.chapter == story.scenario && story.scene == 0 &&
                         (*story.scenario >= 13u && *story.scenario <= 15u);
    const u64 woods_flags = woods ? scene_flag_mask(story, 1) : 0;
    const u64 manor_flags = manor ? scene_flag_mask(story, 2) : 0;
    const u64 wyndia_flags = wyndia ? scene_flag_mask(story, 3) : 0;
    const u64 midgame_flags = midgame ? scene_flag_mask(story, *story.scenario) : 0;
    const u64 timeskip_flags = timeskip ? scene_flag_mask(story, *story.scenario) : 0;
    const u64 sea_ship_flags = sea_ship ? scene_flag_mask(story, *story.scenario) : 0;
    const u64 endgame_flags = endgame ? scene_flag_mask(story, *story.scenario) : 0;
    const u32 leader = story.leader.value_or(0u);
    const u32 party_size = static_cast<u32>(roster.active.size());
    f32 distance = 0;
    for (u32 i = 0; i < steps; ++i) {
        // Resolve each axis separately so that the party can slide along a blocked ledge.
        const Vec2 from = p;
        const Vec2 next = p + motion / static_cast<f32>(steps);
        // Actor_WalkStep submits the candidate coordinates before committing
        // motion. SCENA00 blocks the escape step but lets the capture step land.
        if (mine) {
            const auto trigger = compat::mine_step(field.map.area_id == "area024" ? 24u : 2u, room, next.x,
                                                   story.test(0x0206, 0, room), story.test(0x0207, 0, room));
            if (trigger.scene) field.trigger_x = next.x;
            if (trigger.blocks_step) break;
        }
        if (woods) {
            if (const auto hit = probe_woods_segment(*area_num, from, next, woods_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
            const int ix = static_cast<int>(std::floor(next.x));
            const int iy = static_cast<int>(std::floor(next.y));
            // In-scene position listeners from Scene_RooftopConfrontationRun (AREA023)
            // and Scene_RunNueHunt (AREA022).
            if (*area_num == 23 && !story.test(0x0209, 1, 0) && (ix == 27 || ix == 28) && iy < 36) {
                field.trigger_scene = ScenarioTarget{8, 1};
                break;
            }
            if (*area_num == 22) {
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
        if (manor) {
            if (const auto hit = probe_manor_segment(*area_num, room, party_size, from, next, manor_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (wyndia) {
            if (const auto hit = probe_wyndia_segment(*area_num, room, from, next, wyndia_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (midgame) {
            if (const auto hit = probe_midgame_segment(*story.scenario, *area_num, from, next, midgame_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (timeskip) {
            if (const auto hit =
                    probe_timeskip_segment(*story.scenario, *area_num, room, leader, from, next, timeskip_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (sea_ship) {
            if (const auto hit = probe_sea_ship_segment(*story.scenario, *area_num, room, from, next, sea_ship_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (endgame) {
            if (const auto hit =
                    probe_endgame_segment(*story.scenario, *area_num, room, leader, from, next, endgame_flags)) {
                field.trigger_pos = hit->second;
                if (hit->first.blocks_step) break;
            }
        }
        if (can_step(field, p, {next.x, p.y})) {
            p.x = next.x;
        } else if (try_start_ladder(field, player, p, {next.x, p.y})) {
            break;
        }
        if (can_step(field, p, {p.x, next.y})) {
            p.y = next.y;
        } else if (try_start_ladder(field, player, p, {p.x, next.y})) {
            break;
        }
        distance += glm::distance(from, p);
        player = ground(field, p);
        if (glm::distance(player, field.trail.breadcrumbs.front()) > 0.15f) {
            record_leader_breadcrumb(field.trail, player);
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
};

const PersonalAction* current_action(const SimWorld& world, const PartyRoster& roster) {
    if (roster.active.empty()) return nullptr;
    const auto* name = world.registry().try_get<MemberName>(roster.active.front());
    if (!name) return nullptr;
    static constexpr auto actions = std::to_array<PersonalAction>({
        {"Ryu", FieldActionKind::Slash, "Slash"},
        {"Nina", FieldActionKind::Glide, "Glide"},
        {"Rei", FieldActionKind::Picklock, "Picklock"},
        {"Garr", FieldActionKind::Push, "Push"},
        {"Momo", FieldActionKind::Cannon, "Cannon"},
        {"Peco", FieldActionKind::Bash, "Bash"},
        {"Teepo", FieldActionKind::Dash, "Dash"},
    });
    const auto* found = std::ranges::find(actions, name->name, &PersonalAction::actor);
    return found == actions.end() ? nullptr : found;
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
    if (action->kind == FieldActionKind::Glide || action->kind == FieldActionKind::Dash) {
        field.burst_timer = 0.3f;
        field.burst = Vec2{field.facing.x, field.facing.z} * 7.0f;
        field.message = action->label;
        return;
    }
    const auto e = nearest_target(world, field, player);
    if (e == entt::null) {
        field.message = std::format("{}    /    No target", action->label);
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
}

u64 reward_id(const FieldObject& object) {
    if (!object.placement) return 0;
    const u64 item = object.placement->item_proto_id;
    const auto category = static_cast<u32>(item >> 32u);
    return category ? item_id(category - 1u, static_cast<u32>(item)) : item;
}

FieldEvent interact(Exploration& field, SimWorld& world, Vec3 player, Inventory& inventory, const ItemCatalog* items,
                    const SceneDispatch* dispatch) {
    // SCENA03..06 cell interact triggers (Boumore burst, Tower rocket, Dump levers, Lighthouse generator/beacon).
    if (field.story.scenario && field.story.chapter == field.story.scenario && field.story.scene == 0) {
        const u32 cx = static_cast<u32>(std::max(0.f, std::floor(player.x)));
        const u32 cy = static_cast<u32>(std::max(0.f, std::floor(player.z)));
        const auto area_id = parse_area_index(field.map.area_id);
        if (area_id && *field.story.scenario == 3 && *area_id == 99u && !field.story.test(0x021d, 3, 0)) {
            const u32 facing = field.facing.z < -0.5f ? 1u : 0u;
            const auto cell = compat::wyndia_cell(99u, cx, cy, facing);
            if (cell.scene) {
                field.trigger_scene = ScenarioTarget{cell.scene, cell.sub_step};
                return FieldEvent::Scenario;
            }
        } else if (area_id && *field.story.scenario == 4 && *area_id == 48u) {
            const u32 facing = field.facing.z > 0.5f ? 5u : 0u;
            const auto cell = compat::tower_cell(48u, cx, cy, facing);
            if (cell.scene) {
                field.trigger_scene = ScenarioTarget{cell.scene, cell.sub_step};
                return FieldEvent::Scenario;
            }
        } else if (area_id && *field.story.scenario == 6 && *area_id == 77u) {
            const u32 facing = field.facing.z < -0.5f ? 1u : 0u;
            const auto cell = compat::rhapala_cell(77u, cx, cy, facing, scene_flag_mask(field.story, 6), 0u, false);
            if (cell.scene) {
                field.trigger_scene = ScenarioTarget{cell.scene, cell.sub_step};
                return FieldEvent::Scenario;
            }
        }
    }
    const entt::entity e = nearby(world, field, player);
    if (e == entt::null) return FieldEvent::None;
    const auto& action = world.registry().get<Interactable>(e);
    if (action.kind == InteractionKind::SearchSpot && action.triggered) return FieldEvent::None;
    const auto result = trigger_interaction(world, e, field.facing);
    const auto& object = world.registry().get<FieldObject>(e);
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
                    const auto cell = compat::woods_cell(8, 50, 22, 7, scene_flag_mask(field.story, 1));
                    if (cell.scene) {
                        field.trigger_scene = ScenarioTarget{cell.scene, cell.sub_step};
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
                const auto flags = scene_flag_mask(field.story, 1);
                auto hit = probe_woods_segment(*area_num, from, across, flags);
                if (!hit) hit = probe_woods_segment(*area_num, center_from, center_across, flags);
                if (hit && hit->first.blocks_step) {
                    field.trigger_pos = hit->second;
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
            field.destination = std::format("area{:03}", object.value);
            field.destination_position = object.placement->destination;
        }
        return FieldEvent::Warp;
    case PlacementKind::Shop:
    case PlacementKind::Inn:
        if (object.placement) field.service_id = object.value;
        return object.kind == PlacementKind::Shop ? FieldEvent::Shop : FieldEvent::Inn;
    case PlacementKind::Camp:
        return FieldEvent::Camp;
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

} // namespace

bool enter_field(Exploration& field, SimWorld& world, FieldArea& area, const PartyRoster& roster, const FieldMap& data,
                 bool restore_position, Opt<Vec2> destination, const FieldStory& story, const SceneDispatch* dispatch) {
    const usize count = static_cast<usize>(data.width) * data.height;
    if (count == 0 || data.tiles.size() != count) return false;
    field.map = AreaDef{data.area_id, data.width, data.height, {}, data.tiles};
    field.atlas = {0, 0, 0, 0, data.atlas_width, data.atlas_height, {}, 0, data.atlas};
    field.terrain.resize(count);
    for (usize i = 0; i < count; ++i) {
        auto& tile = field.terrain[i];
        tile.corners.fill(0);
        if (i < data.corners.size()) {
            std::ranges::transform(data.corners[i], tile.corners.begin(), [](i8 raw) { return raw / 16.0f; });
        }
        tile.texture = i < data.grid.size() ? data.grid[i] : 0u;
        const u32 fallback = data.tiles[i] == 0 ? 0x926b46u : 0x543a28u;
        const u32 color = i < data.colors.size() ? data.colors[i] : fallback;
        tile.tint = Vec4{color & 255u, (color >> 8u) & 255u, (color >> 16u) & 255u, 255u} / 255.0f;
    }
    const auto entry = reachable_cells(field.map, data);
    field.preview = entry.largest.empty();
    const Vec2 spawn = select_arrival(field.map, data, entry.largest, destination ? destination : entry.entrance);
    const Vec2 saved{area.player_pos.x, area.player_pos.z};
    const Opt<f32> saved_yaw = restore_position ? area.camera_yaw : std::nullopt;
    const Opt<f32> saved_distance = restore_position ? area.camera_distance : std::nullopt;
    const Vec3 saved_facing = restore_position ? area.facing : Vec3{0.0f, 0.0f, 1.0f};
    const Vec3 player = ground(field, restore_position && walkable(field.map, saved) ? saved : spawn);
    area = FieldArea{data.area_id, data.width, data.height, player, saved_yaw, saved_distance, saved_facing};
    field.data = &data;
    field.origin = spawn;
    field.return_to_previous = false;
    field.destination.clear();
    field.service_id.reset();
    field.action_index.reset();
    field.trigger_x.reset();
    field.trigger_pos.reset();
    field.trigger_scene.reset();
    field.message.clear();
    field.ladder = {};
    field.facing = glm::length(saved_facing) > 0.1f ? glm::normalize(saved_facing) : Vec3{0.0f, 0.0f, 1.0f};
    populate(world, field, player, roster, story, dispatch, true);
    for (const entt::entity e : roster.active) {
        world.registry().emplace_or_replace<Transform>(e, Transform{player});
        world.registry().emplace_or_replace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{player});
        world.registry().emplace_or_replace<engine::sim::Teleported>(e);
    }
    field.trail.breadcrumbs.clear();
    field.trail.spacing_steps = 5;
    record_leader_breadcrumb(field.trail, player);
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
    field.camera.yaw_rad = saved_yaw && std::isfinite(*saved_yaw) ? *saved_yaw : -std::numbers::pi_v<f32> * 0.75f;
    area.camera_yaw = field.camera.yaw_rad;
    area.camera_distance = field.camera.distance;
    area.facing = field.facing;
    step_camera_rig(field.camera, player, 0, 0, true, 0);
    field.encounters = EncounterZone{StrId{data.area_id}, 1.0f / 28.0f, 0, {}};
    if (!data.formations.empty()) field.encounters.formations.push_back("local"_id);
    field.walking = false;
    field.burst_timer = 0;
    field.message_timer = 0;
    return true;
}

FieldEvent step_field(Exploration& field, SimWorld& world, FieldArea& area, PartyRoster& roster, Inventory& inventory,
                      const InputSnapshot& input, f32 dt, const ItemCatalog* items, const FieldStory& story,
                      const SceneDispatch* dispatch) {
    if (field.data) populate(world, field, area.player_pos, roster, story, dispatch);
    const bool confirm = (input.pressed_mask & engine::sim::HostInputConfirm) != 0u;
    if ((input.pressed_mask & engine::sim::HostInputNext) != 0u) field.camera.yaw_rad -= std::numbers::pi_v<f32> * 0.5f;
    if ((input.pressed_mask & engine::sim::HostInputPrevious) != 0u)
        field.camera.yaw_rad += std::numbers::pi_v<f32> * 0.5f;
    if (field.preview) return confirm ? FieldEvent::Warp : FieldEvent::None;
    if (!std::isfinite(dt) || dt < 0) return FieldEvent::None;
    field.message_timer -= dt;
    step_actor_locomotion(world, dt);
    const Vec2 axis = move_axis(input, field.camera);
    if (axis != Vec2{}) field.facing = {axis.x, 0, axis.y};
    if (input.pressed_mask & engine::sim::HostInputLeader) {
        field.burst_timer = 0;
        field.message_timer = 1.5f;
        if (!switch_party_leader(roster, 1)) {
            field.message = "No other active member";
        } else {
            const auto* name = world.registry().try_get<MemberName>(roster.active.front());
            if (field.data) populate(world, field, area.player_pos, roster, story, dispatch);
            field.message = name ? std::format("Leader    /    {}", name->display()) : "Leader changed";
        }
    }
    if (input.pressed_mask & engine::sim::HostInputAction) use_action(field, world, roster, area.player_pos);
    if (field.ladder.active) {
        field.ladder.progress += dt / std::max(0.05f, field.ladder.duration);
        const f32 t = std::min(1.0f, field.ladder.progress);
        const Vec3 prev = area.player_pos;
        area.player_pos = glm::mix(field.ladder.from, field.ladder.to, t);
        if (t >= 1.0f) field.ladder.active = false;
        field.walking = true;
        field.stride += glm::distance(prev, area.player_pos) * 6.5f;
        if (!roster.active.empty()) {
            if (glm::distance(area.player_pos, field.trail.breadcrumbs.front()) > 0.15f)
                record_leader_breadcrumb(field.trail, area.player_pos);
            world.registry().emplace_or_replace<Transform>(roster.active.front(), Transform{area.player_pos});
            field.trail.max_breadcrumbs = field.trail.spacing_steps * roster.active.size();
            update_follower_chain(world, roster, field.trail);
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
    field.walking = distance > 0 || field.ladder.active;
    if (field.walking && field.data && !field.data->music_zones.empty())
        populate(world, field, area.player_pos, roster, story, dispatch);
    field.stride += distance * 6.5f;
    area.camera_yaw = field.camera.yaw_rad;
    area.camera_distance = field.camera.distance;
    area.facing = field.facing;
    step_camera_rig(field.camera, area.player_pos, 0, 0, false, dt);
    if (field.trigger_x || field.trigger_pos || field.trigger_scene) return FieldEvent::Scenario;
    if (confirm) return interact(field, world, area.player_pos, inventory, items, dispatch);
    const auto roll = step_encounter_danger(world, field.encounters, field.rng, distance);
    return roll.triggered ? FieldEvent::Battle : FieldEvent::None;
}

namespace {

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
    auto best = std::numeric_limits<f32>::lowest();
    constexpr u32 rows = 5;
    constexpr u32 columns = 11;
    for (usize i = 0; i < field.terrain.size(); ++i) {
        const auto candidate = center(field.map, i);
        const auto delta = candidate - origin;
        const f32 distance = glm::dot(delta, delta);
        if (distance > 100 || !field.terrain[i].texture) continue;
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
            camera.origin = ground(field, candidate);
        }
    }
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

struct Surface {
    std::array<Vec2, 4> corners;
    Vec4 tint;
    f32 depth;
    u32 texture;
};

// Depth along the viewing axis keeps cliffs, roofs and floors together on camera turns.
void project_face(std::vector<Surface>& visible, const Projection& camera, const MapQuad& face, Vec4 tint) {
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
    visible.push_back({points, tint, depth, face.texture});
}

bool animation_enabled(const FieldStory& story, u16 gate) {
    if (gate == 0x4001) return true;
    // The only FC01 animation in AREA038 starts enabled. FE gates require
    // scene registers which the field session does not yet expose.
    if (gate >= 0x4000) return gate == 0xfc01;
    const u32 bank = ((gate >> 8u) & 31u) + ((gate & 255u) >> 6u);
    return story.test(FieldStory::local_flag(bank, gate & 63u), bank, 0) != ((gate & 0x2000u) != 0);
}

void animate_tiles(const Exploration& field, std::vector<Surface>& visible, u32 capacity, u64 ticks,
                   RenderFrameOutput& frame) {
    if (!field.data || field.data->animations.empty()) return;
    std::vector<u32> slots(capacity);
    u32 active = 0;
    for (const auto& clip : field.data->animations) {
        if (!clip.period || clip.slot >= capacity || !animation_enabled(field.story, clip.gate)) continue;
        // The NTSC field loop advances every two vertical blanks.
        const u64 phase = (ticks / 2) % clip.period;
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

void draw_terrain(const Exploration& field, const Projection& camera, RenderFrameOutput& frame, u64 ticks) {
    frame.clear_color = {0.049f, 0.098f, 0.187f, 1.0f};
    const u32 columns = field.atlas.width / 16u;
    const auto capacity = columns * (field.atlas.height / 16u);
    u32 atlas = 0;
    if (capacity) {
        frame.images.push_back(field.atlas);
        atlas = static_cast<u32>(frame.images.size());
    }
    std::vector<Surface> visible;
    visible.reserve(field.terrain.size());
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
        for (const auto& face : field.data->geometry) {
            if (face.texture && face.texture < capacity) project_face(visible, camera, face, Vec4{1});
        }
    }
    frame.counters.emplace_back("geometry", visible.size() - floors);
    if (atlas) animate_tiles(field, visible, capacity, ticks, frame);
    std::ranges::stable_sort(visible, {}, &Surface::depth);
    for (const auto& surface : visible) {
        const auto& [a, b, c, d] = surface.corners;
        if (!atlas) {
            triangle(frame, a, b, c, surface.tint, 1);
            triangle(frame, b, d, c, surface.tint, 1);
            continue;
        }
        const Vec2 uv{16 * (surface.texture % columns), 16 * (surface.texture / columns)};
        constexpr Vec2 u{16, 0};
        constexpr Vec2 v{0, 16};
        frame.triangles.push_back({a, b, c, surface.tint, 1, atlas, uv, uv + u, uv + v});
        frame.triangles.push_back({b, d, c, surface.tint, 1, atlas, uv + u, uv + u + v, uv + v});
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
        const bool moving = route.mode == LocomotionMode::Route || route.mode == LocomotionMode::Walk;
        const auto* pose = moving && !opened ? art->motion.sample(static_cast<u32>(route.timer * 30.0f)) : nullptr;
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
            if (action && !object.placement) field_label(frame, p, camera, object_name(object.kind), jade);
            continue;
        }
        const f32 height = static_cast<f32>(sprite.height) * camera.dy / 32.0f;
        const f32 half_width = static_cast<f32>(sprite.width) * camera.dx / 64.0f;
        if (p.y < 0 || p.y - height > 1 || p.x + half_width < 0 || p.x - half_width > 1) continue;
        if (object.kind == PlacementKind::Actor) shadow(frame, p, camera.dx, camera.dy);
        const bool left = moving ? glm::dot(camera.right, Vec2{std::sin(route.yaw_rad), std::cos(route.yaw_rad)}) < 0
                                 : art->facing_left;
        // Animation clips face right. The static actor images were imported facing left.
        draw_sprite(frame, sprite, p, height, camera.dy / camera.dx, pose ? !left : left, 3);
    }
}

void draw_party(const Exploration& field, SimWorld& world, const PartyRoster& roster, const Projection& camera,
                RenderFrameOutput& frame) {
    const f32 stride = field.walking ? std::sin(field.stride) : 0.0f;
    const bool left = glm::dot(camera.right, Vec2{field.facing.x, field.facing.z}) < 0;
    for (usize i = roster.active.size(); i-- > 0;) {
        if (i * field.trail.spacing_steps >= field.trail.breadcrumbs.size()) continue;
        const entt::entity e = roster.active[i];
        const Vec2 p = camera.project(world.registry().get<Transform>(e).position);
        const auto* name = world.registry().try_get<MemberName>(e);
        if (frame.sprites.empty()) {
            if (name) field_label(frame, p, camera, name->display(), cream);
            continue;
        }
        const auto ordinal = static_cast<u32>(i);
        const auto index = name ? actor_index(name->name, ordinal) : ordinal;
        shadow(frame, p, camera.dx, camera.dy);
        const auto* appearance = world.registry().try_get<FieldAppearance>(e);
        const bool pajamas = appearance && appearance->character == FieldAppearance::ryu_pajamas;
        const bool whelp = name && name->name == "Whelp";
        if (!i && appearance) frame.counters.emplace_back("appearance", appearance->character);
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
    const f32 half = (0.042f + static_cast<f32>(prompt.size()) * 0.008f) * unit / aspect;
    rect(frame, 0.5f - half, 0.84f, 2 * half, 0.064f * unit, ink, 7);
    label(frame, 0.5f - half + 0.038f * unit / aspect, 0.84f + 0.013f * unit, 0.029f * unit, prompt, gold, 8);
}

} // namespace

Vec2 draw_field(const Exploration& field, SimWorld& world, const FieldArea& area, const PartyRoster& roster,
                RenderFrameOutput& frame, ViewportRect viewport, FieldView mode, u64 ticks) {
    const auto view = compute_camera_framing(world, field.camera, viewport, 1);
    const Vec2 down = down_axis(field.camera);
    Projection camera{area.player_pos,
                      down,
                      {down.y, -down.x},
                      std::sin(field.camera.pitch_rad),
                      std::cos(field.camera.pitch_rad),
                      1.0f / view.visible_world_width,
                      1.0f / view.visible_world_height};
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
    draw_terrain(field, camera, frame, ticks);
    // START.EMI places the crystal on a trigger cell. The nearest walkable
    // spawn used after the cutscene is offset from the authored position.
    const auto player =
        camera.project(mode == FieldView::Awakening ? Vec3{99, area.player_pos.y, 12} : area.player_pos);
    if (mode == FieldView::Background) return player;
    draw_objects(field, world, camera, frame);
    if (!field.preview && mode != FieldView::Awakening) draw_party(field, world, roster, camera, frame);
    if (mode == FieldView::Play) {
        draw_hud(field, world, area, roster, frame, view.aspect);
        const i64 deg = std::llround(field.camera.yaw_rad * (180.0f / std::numbers::pi_v<f32>));
        const u64 yaw_deg = static_cast<u64>(((deg % 360) + 360) % 360);
        const u64 elev = static_cast<u64>(std::max<i64>(0, std::llround(area.player_pos.y * 16.0f)));
        frame.counters.emplace_back("elev", elev);
        frame.counters.emplace_back("yaw_deg", yaw_deg);
        if (field.ladder.active) frame.counters.emplace_back("climbing", 1u);
    }
    return player;
}

} // namespace bof3
