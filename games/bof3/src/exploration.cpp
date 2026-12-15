#include "exploration.hpp"

#include "draw.hpp"
#include "session.hpp"
#include "sprite.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>

namespace bof3 {
namespace {

using engine::sim::AreaGridPayload;
using engine::sim::InputSnapshot;
using engine::sim::SimWorld;
using engine::sim::Transform;

constexpr Vec4 ink{0.047f, 0.091f, 0.17f, 0.96f};
constexpr Vec4 gold{1.0f, 0.815f, 0.443f, 1.0f};
constexpr Vec4 cream{1.0f, 0.962f, 0.819f, 1.0f};
constexpr Vec4 jade{0.43f, 0.96f, 0.83f, 1.0f};
constexpr f32 diagonal = std::numbers::sqrt2_v<f32> * 0.5f;

struct Landmark {
    StrView name;
    FieldEvent event;
    Vec2 offset;
};

constexpr std::array<Landmark, 5> landmarks{{{"Chest", FieldEvent::None, {2, -2}},
                                             {"Shop", FieldEvent::Shop, {-2, 2}},
                                             {"Warp", FieldEvent::Warp, {-3, -3}},
                                             {"Inn", FieldEvent::Inn, {4, 1}},
                                             {"Camp", FieldEvent::Camp, {1, 4}}}};

Vec2 center(const AreaDef& map, usize index) {
    const usize row = index / map.width;
    return {static_cast<f32>(index % map.width) + 0.5f, static_cast<f32>(row) + 0.5f};
}

bool walkable(const AreaDef& map, Vec2 p) {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(map.width) && p.y < static_cast<f32>(map.height) &&
           is_cell_walkable(map, static_cast<u32>(p.x), static_cast<u32>(p.y));
}

Vec3 ground(const Exploration& field, Vec2 p) {
    const auto& corners = field.terrain[static_cast<usize>(p.y) * field.map.width + static_cast<usize>(p.x)].corners;
    const Vec2 fraction = glm::fract(p);
    const f32 low = std::lerp(corners[0], corners[1], fraction.x);
    const f32 high = std::lerp(corners[2], corners[3], fraction.x);
    return {p.x, std::lerp(low, high, fraction.y), p.y};
}

// Prefer the largest connected region. The visual center of an area is often an inaccessible void.
std::vector<Vec2> reachable_cells(const AreaDef& map) {
    std::vector<u8> visited = map.walkmesh_cells;
    std::vector<Vec2> largest;
    std::vector<Vec2> cells;
    for (usize i = 0; i < visited.size(); ++i) {
        if (visited[i] != 0u) continue;
        cells.clear();
        const auto enqueue = [&](usize j) {
            if (visited[j] != 0u) return;
            visited[j] = 1u;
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
        if (cells.size() > largest.size()) cells.swap(largest);
    }
    return largest;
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
        for (const Landmark& mark : landmarks) {
            if (!visible(p + mark.offset)) result += 5.0f;
            if (!visible(p + mark.offset * 0.5f)) result += 7.0f;
        }
        return std::pair{!visible(p), result};
    };
    return *std::ranges::min_element(cells, std::less<>{}, cost);
}

Str chest_key(const AreaDef& map) {
    return "bof3.chest." + map.area_id;
}

// The slice's service NPCs are placed on reachable cells, independent of the retail scenario scripts.
void populate(SimWorld& world, const Exploration& field, Vec2 origin, Span<const Vec2> cells) {
    std::vector<Vec2> occupied{origin};
    for (const auto& mark : landmarks) {
        const auto cost = [&](Vec2 p) {
            f32 score = glm::distance(p, origin + mark.offset);
            for (const Vec2 spot : occupied) {
                if (glm::distance(p, spot) < 1.5f) score += 12.0f;
            }
            return score;
        };
        const Vec2 p = *std::ranges::min_element(cells, std::less<>{}, cost);
        if (std::ranges::contains(occupied, p)) continue;
        occupied.push_back(p);
        const bool chest = mark.event == FieldEvent::None;
        const Interactable action{StrId{mark.name},
                                  chest ? InteractionKind::SearchSpot : InteractionKind::Talk,
                                  1.5f,
                                  "field.interact"_id,
                                  chest ? 150 : 0,
                                  chest && world.mod_saves().get(chest_key(field.map)).has_value()};
        ActorLocomotion route{};
        if (mark.event == FieldEvent::Shop) {
            route.mode = LocomotionMode::Pace;
            route.speed = 0.3f;
            route.waypoints = {ground(field, p - Vec2{0.22f, 0}), ground(field, p + Vec2{0.22f, 0})};
        }
        (void)spawn_field_actor(world, mark.name, ground(field, p), std::move(route), action);
    }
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

f32 move_player(Exploration& field, SimWorld& world, const PartyRoster& roster, Vec3& player, Vec2 motion) {
    Vec2 p{player.x, player.z};
    const auto steps = static_cast<u32>(std::ceil(glm::length(motion) / 0.2f));
    f32 distance = 0;
    for (u32 i = 0; i < steps; ++i) {
        // Resolve each axis separately so that the party can slide along a blocked ledge.
        const Vec2 from = p;
        const Vec2 next = p + motion / static_cast<f32>(steps);
        if (walkable(field.map, {next.x, p.y})) p.x = next.x;
        if (walkable(field.map, {p.x, next.y})) p.y = next.y;
        distance += glm::distance(from, p);
        player = ground(field, p);
        if (glm::distance(player, field.trail.breadcrumbs.front()) > 0.15f) {
            record_leader_breadcrumb(field.trail, player);
        }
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
    if (facing != entt::null) return facing;
    auto view = world.registry().view<const Transform, const Interactable>();
    for (const entt::entity e : view) {
        if (glm::distance(view.get<const Transform>(e).position, player) < 0.8f) return e;
    }
    return entt::null;
}

FieldEvent interact(Exploration& field, SimWorld& world, Vec3 player, Inventory& inventory) {
    const entt::entity e = nearby(world, field, player);
    if (e == entt::null) return FieldEvent::None;
    const auto& action = world.registry().get<Interactable>(e);
    if (action.kind == InteractionKind::SearchSpot && action.triggered) return FieldEvent::None;
    const auto result = trigger_interaction(world, e, field.facing);
    if (action.kind == InteractionKind::SearchSpot) {
        inventory.zenny =
            std::min(inventory.zenny, std::numeric_limits<i64>::max() - result.popup_value) + result.popup_value;
        apply_caps_to_inventory(world, inventory);
        constexpr std::array opened{byte{1}};
        world.mod_saves().set(chest_key(field.map), opened);
        field.found_timer = 2.0f;
    }
    for (const auto& mark : landmarks) {
        if (action.id == StrId{mark.name}) return mark.event;
    }
    return FieldEvent::None;
}

} // namespace

bool enter_field(Exploration& field, SimWorld& world, FieldArea& area, const PartyRoster& roster,
                 const AreaGridPayload& data, bool restore_position) {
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
    const auto cells = reachable_cells(field.map);
    field.preview = cells.empty();
    const Vec2 spawn = field.preview
                           ? center(field.map, static_cast<usize>(data.height / 2) * data.width + data.width / 2)
                           : arrival(field.map, cells, data.colors);
    const Vec2 saved{area.player_pos.x, area.player_pos.z};
    const Vec3 player = ground(field, restore_position && walkable(field.map, saved) ? saved : spawn);
    area = FieldArea{data.area_id, data.width, data.height, player};
    for (const entt::entity e : world.registry().view<Interactable, ActorLocomotion>()) world.registry().destroy(e);
    if (!field.preview) populate(world, field, spawn, cells);
    for (const entt::entity e : roster.active) {
        world.registry().emplace_or_replace<Transform>(e, Transform{player});
        world.registry().emplace_or_replace<engine::sim::PrevTransform>(e, engine::sim::PrevTransform{player});
        world.registry().emplace_or_replace<engine::sim::Teleported>(e);
    }
    field.trail.breadcrumbs.clear();
    field.trail.spacing_steps = 5;
    record_leader_breadcrumb(field.trail, player);
    field.camera.yaw_rad = -std::numbers::pi_v<f32> * 0.75f;
    step_camera_rig(field.camera, player, 0, 0, true, 0);
    field.encounters = EncounterZone{StrId{data.area_id}, 1.0f / 28.0f, 0, {}};
    if (!data.units.empty()) field.encounters.formations.push_back("local"_id);
    field.walking = false;
    field.found_timer = 0;
    return true;
}

FieldEvent step_field(Exploration& field, SimWorld& world, FieldArea& area, PartyRoster& roster, Inventory& inventory,
                      const InputSnapshot& input, f32 dt) {
    const bool confirm = (input.pressed_mask & engine::sim::HostInputConfirm) != 0u;
    if ((input.pressed_mask & engine::sim::HostInputNext) != 0u) field.camera.yaw_rad -= std::numbers::pi_v<f32> * 0.5f;
    if ((input.pressed_mask & engine::sim::HostInputPrevious) != 0u)
        field.camera.yaw_rad += std::numbers::pi_v<f32> * 0.5f;
    if (field.preview) return confirm ? FieldEvent::Warp : FieldEvent::None;
    if (!std::isfinite(dt) || dt < 0) return FieldEvent::None;
    field.clock += dt;
    field.found_timer -= dt;
    step_actor_locomotion(world, dt);
    const Vec2 axis = move_axis(input, field.camera);
    if (axis != Vec2{}) field.facing = {axis.x, 0, axis.y};
    const f32 distance = move_player(field, world, roster, area.player_pos, axis * (3.5f * dt));
    field.walking = distance > 0;
    field.stride += distance * 6.5f;
    step_camera_rig(field.camera, area.player_pos, 0, 0, false, dt);
    if (confirm) return interact(field, world, area.player_pos, inventory);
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

void draw_tile(const Exploration& field, const Projection& camera, RenderFrameOutput& frame, u32 x, u32 z, u32 atlas) {
    const usize index = static_cast<usize>(z) * field.map.width + x;
    const auto& tile = field.terrain[index];
    const auto& h = tile.corners;
    const bool blocked = field.map.walkmesh_cells[index] != 0u;
    if (blocked && tile.tint == Vec4{0, 0, 0, 1}) return;
    const f32 px = static_cast<f32>(x);
    const f32 pz = static_cast<f32>(z);
    const Vec2 a = camera.project({px, h[0], pz});
    if (a.x < -2 * camera.dx || a.x > 1 + 2 * camera.dx) return;
    const Vec2 b = camera.project({px + 1, h[1], pz});
    const Vec2 c = camera.project({px, h[2], pz + 1});
    const Vec2 d = camera.project({px + 1, h[3], pz + 1});
    if (std::min({a.y, b.y, c.y, d.y}) > 1 || std::max({a.y, b.y, c.y, d.y}) < -camera.dy) return;
    const f32 slope = std::clamp((h[0] - h[3]) * 0.25f, -0.25f, 0.25f);
    const f32 light = blocked ? 0.73f : 1.15f;
    const Vec4 tint = Vec4{light + slope, light + slope, light + slope, 1};
    if (atlas && tile.texture != 0u) {
        const u32 columns = field.atlas.width / 16u;
        const Vec2 uv{16 * (tile.texture % columns), 16 * (tile.texture / columns)};
        const Vec2 u{16, 0};
        const Vec2 v{0, 16};
        frame.triangles.push_back({a, b, c, tint, 1, atlas, uv, uv + u, uv + v});
        frame.triangles.push_back({b, d, c, tint, 1, atlas, uv + u, uv + u + v, uv + v});
    } else {
        const f32 shade = (x + z) % 2u == 0u ? 1.0f : 0.94f;
        const Vec4 color = tint * tile.tint * Vec4{shade, shade, shade, 1};
        triangle(frame, a, b, c, color, 1);
        triangle(frame, b, d, c, color, 1);
    }
}

void draw_terrain(const Exploration& field, const Projection& camera, RenderFrameOutput& frame) {
    frame.clear_color = {0.049f, 0.098f, 0.187f, 1.0f};
    u32 texture = 0;
    if (field.atlas.width >= 16u && field.atlas.height >= 16u) {
        frame.images.push_back(field.atlas);
        texture = static_cast<u32>(frame.images.size());
    }
    // Orthographic painter order reverses at each quarter-turn.
    const u32 w = field.map.width;
    const u32 h = field.map.height;
    for (u32 row = 0; row < h; ++row) {
        const u32 z = camera.down.y > 0 ? row : h - 1 - row;
        for (u32 col = 0; col < w; ++col) {
            const u32 x = camera.down.x > 0 ? col : w - 1 - col;
            draw_tile(field, camera, frame, x, z, texture);
        }
    }
}

void shadow(RenderFrameOutput& frame, Vec2 p, f32 dx, f32 dy) {
    constexpr Vec4 color{0.04f, 0.052f, 0.13f, 0.56f};
    const Vec2 a{dx * 0.5f, 0};
    const Vec2 b{0, dy * 0.19f};
    triangle(frame, p - a, p - b, p + a, color, 2);
    triangle(frame, p + a, p + b, p - a, color, 2);
}

void draw_landmark(RenderFrameOutput& frame, const Projection& camera, Vec2 p, const Interactable& action, f32 time) {
    const f32 dx = camera.dx;
    const f32 dy = camera.dy;
    const f32 pulse = std::sin(time * 4.0f);
    shadow(frame, p, dx, dy);
    if (action.id == "Chest"_id) {
        rect(frame, p.x - 0.4f * dx, p.y - 0.56f * dy, 0.8f * dx, 0.56f * dy, ink, 3);
        rect(frame, p.x - 0.35f * dx, p.y - 0.51f * dy, 0.7f * dx, 0.45f * dy, Vec4{0.59f, 0.214f, 0.08f, 1}, 3);
        rect(frame, p.x - 0.35f * dx, p.y - 0.49f * dy, 0.7f * dx, 0.17f * dy, action.triggered ? ink : gold, 3);
        rect(frame, p.x - 0.08f * dx, p.y - 0.36f * dy, 0.16f * dx, 0.2f * dy, action.triggered ? ink : cream, 3);
    } else if (action.id == "Warp"_id) {
        const Vec2 mid = p - Vec2{0, (0.72f + pulse * 0.10f) * dy};
        const Vec2 a{0.34f * dx, 0};
        const Vec2 b{0, 0.56f * dy};
        triangle(frame, mid - a, mid - b, mid + b, jade, 3);
        triangle(frame, mid + b, mid - b, mid + a, Vec4{0.18f, 0.53f, 0.88f, 1}, 3);
        triangle(frame, mid - a, mid - b, mid, cream, 3);
    } else if (action.id == "Camp"_id) {
        const Vec2 a{0.36f * dx, 0};
        const Vec2 b{0, (1.0f + pulse * 0.1f) * dy};
        triangle(frame, p - a, p - b - a * 0.4f, p + a, Vec4{1, 0.295f, 0.12f, 1}, 3);
        triangle(frame, p - a * 0.8f, p - b * 0.7f + a * 0.65f, p + a * 0.8f, gold, 3);
    } else {
        draw_actor(frame, p, 1.38f * dy, dy / dx, action.id == "Shop"_id ? 7u : 8u, p.x > 0.5f, 3);
    }
    if (action.triggered && action.id == "Chest"_id) return;
    const f32 y = p.y - (action.kind == InteractionKind::Talk ? 1.65f : 0.92f) * dy;
    const f32 w = 0.12f * dx;
    triangle(frame, {p.x - w, y}, {p.x + w, y}, {p.x, y + 0.14f * dy}, gold, 4);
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
        const auto ordinal = static_cast<u32>(i);
        const auto index = name ? actor_index(name->name, ordinal) : ordinal;
        shadow(frame, p, camera.dx, camera.dy);
        draw_actor(frame, p, 1.52f * camera.dy, camera.dy / camera.dx, index, left, 5, stride);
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
    } else if (field.found_timer > 0) {
        prompt = "Found 150 Zenny";
    } else if (const auto e = nearby(world, field, area.player_pos); e != entt::null) {
        const auto& interaction = world.registry().get<Interactable>(e);
        for (const auto& mark : landmarks) {
            if (interaction.id != StrId{mark.name}) continue;
            prompt = (interaction.triggered && mark.event == FieldEvent::None)
                         ? "Empty chest"
                         : std::format("Confirm    /    {}", mark.name);
        }
    }
    if (prompt.empty()) return;
    const f32 half = (0.042f + static_cast<f32>(prompt.size()) * 0.008f) * unit / aspect;
    rect(frame, 0.5f - half, 0.84f, 2 * half, 0.064f * unit, ink, 7);
    label(frame, 0.5f - half + 0.038f * unit / aspect, 0.84f + 0.013f * unit, 0.029f * unit, prompt, gold, 8);
}

} // namespace

void draw_field(const Exploration& field, SimWorld& world, const FieldArea& area, const PartyRoster& roster,
                RenderFrameOutput& frame, ViewportRect viewport) {
    const auto view = compute_camera_framing(world, field.camera, viewport, 1);
    const Vec2 down = down_axis(field.camera);
    const Projection camera{area.player_pos,
                            down,
                            {down.y, -down.x},
                            std::sin(field.camera.pitch_rad),
                            std::cos(field.camera.pitch_rad),
                            1.0f / view.visible_world_width,
                            1.0f / view.visible_world_height};
    draw_terrain(field, camera, frame);
    if (!field.preview) {
        auto props = world.registry().view<const Transform, const Interactable>();
        for (const auto e : props) {
            draw_landmark(frame, camera, camera.project(props.get<const Transform>(e).position),
                          props.get<const Interactable>(e), field.clock);
        }
        draw_party(field, world, roster, camera, frame);
    }
    draw_hud(field, world, area, roster, frame, view.aspect);
}

} // namespace bof3
