#include <bof3/field_controls.hpp>
#include <bof3/rock_collision.hpp>
#include <bof3/types.hpp>

#include "session_field.h"
#include "session_rock_collision.h"

namespace {

using Rock = bof3::RockCollision;

const Rock& rock_policy() {
    return session_field_controls().rocks;
}

Rock::CellQuery cell_query(const RockCellQuery& query) {
    return Rock::CellQuery{
        .raw_x = query.raw_x,
        .raw_y = query.raw_y,
        .actor_z = query.actor_z,
        .grid = query.grid,
        .height_sample = query.height_sample,
        .cell_code = query.cell_code,
    };
}

Rock::PointQuery point_query(const RockPointQuery& query) {
    return Rock::PointQuery{
        .x = query.x,
        .y = query.y,
        .actor_z = query.actor_z,
        .velocity_x = query.velocity_x,
        .velocity_y = query.velocity_y,
        .direction = query.direction,
        .height_probe = query.height_probe,
        .grid = query.grid,
        .height_sample = query.height_sample,
        .cell_code = query.cell_code,
    };
}

Rock::HitQuery hit_query(const RockHitQuery& query) {
    return Rock::HitQuery{
        .x = query.x,
        .y = query.y,
        .find_actor = query.find_actor,
        .signal_actor = query.signal_actor,
        .find_party = query.find_party,
        .signal_party = query.signal_party,
        .set_mode_end = query.set_mode_end,
        .anim_step_loop = query.anim_step_loop,
        .set_draw_mode = query.set_draw_mode,
    };
}

Rock::ProjectileQuery projectile_query(const RockProjectileQuery& query) {
    return Rock::ProjectileQuery{
        .x = query.x,
        .y = query.y,
        .leader_z = query.leader_z,
        .find_actor = query.find_actor,
        .signal_actor = query.signal_actor,
        .height_sample = query.height_sample,
        .cell_code = query.cell_code,
    };
}

} // namespace

bof3::i32 session_rock_cell_blocked(RockCellQuery query) {
    const auto& rules = rock_policy();
    const auto cell = cell_query(query);
    return rules.cell_blocked(rules.context, cell) ? 1 : 0;
}

bof3::i32 session_rock_point_blocked(RockPointQuery query) {
    const auto& rules = rock_policy();
    const auto point = point_query(query);
    return rules.point_blocked(rules.context, point, rules) ? 1 : 0;
}

bof3::i32 session_rock_blocked_ahead(RockAheadQuery query) {
    const auto& rules = rock_policy();
    const Rock::AheadQuery ahead{
        .point = point_query(query.point),
        .step_x = query.step_x,
        .step_y = query.step_y,
    };
    return rules.blocked_ahead(rules.context, ahead, rules) ? 1 : 0;
}

bof3::i32 session_rock_blocked_at_edge(RockPointQuery query) {
    const auto& rules = rock_policy();
    const auto point = point_query(query);
    return rules.blocked_at_edge(rules.context, point, rules) ? 1 : 0;
}

bof3::i32 session_rock_hit(RockHitQuery query) {
    const auto& rules = rock_policy();
    const auto hit = hit_query(query);
    return rules.rock_hit(rules.context, hit) ? 1 : 0;
}

bof3::i32 session_rock_projectile_hit(RockProjectileQuery query) {
    const auto& rules = rock_policy();
    const auto hit = projectile_query(query);
    return rules.projectile_hit(rules.context, hit) ? 1 : 0;
}
