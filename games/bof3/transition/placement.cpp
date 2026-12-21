#include <bof3/field_controls.hpp>
#include <bof3/placement.hpp>

#include "session_field.h"
#include "session_placement.h"

#include <cstdint>

namespace {

using Placement = bof3::PlacementRules;
using Bridge = PlacementProbe;

const Placement& placement_rules() {
    return session_field_controls().placement;
}

int cell_test_corners_trampoline(void* context, int pos_x, int pos_y, int flag, int wanted_code,
                                 std::uint8_t mask_cells) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    return callbacks->cell_test_corners(callbacks->context, pos_x, pos_y, flag, wanted_code,
                                        static_cast<unsigned char>(mask_cells));
}

int height_read_trampoline(void* context, int pos_x, int pos_y) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    return callbacks->height_read(callbacks->context, pos_x, pos_y);
}

Placement::HeightStep height_step_trampoline(void* context, int pos_x, int pos_y, unsigned direction) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    const PlacementHeightStep step = callbacks->height_step(callbacks->context, pos_x, pos_y, direction);
    return {step.height, step.active != 0};
}

int find_actor_trampoline(void* context, int pos_x, int pos_y, int mode) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    return callbacks->find_actor(callbacks->context, pos_x, pos_y, mode);
}

int actor_height_trampoline(void* context) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    return callbacks->actor_height(callbacks->context);
}

void set_actor_height_trampoline(void* context, int height) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    callbacks->set_actor_height(callbacks->context, height);
}

int field_flags_trampoline(void* context) noexcept {
    const auto* callbacks = static_cast<const Bridge*>(context);
    return callbacks->field_flags(callbacks->context);
}

Placement::PlacementQuery map_query(Bridge& callbacks) noexcept {
    Placement::PlacementQuery query{};
    query.pos_x = callbacks.pos_x;
    query.pos_y = callbacks.pos_y;
    query.probe_flag = callbacks.probe_flag;
    query.probe_range = callbacks.probe_range;
    query.context = &callbacks;
    query.cell_test_corners = callbacks.cell_test_corners ? &cell_test_corners_trampoline : nullptr;
    query.height_read = callbacks.height_read ? &height_read_trampoline : nullptr;
    query.height_step = callbacks.height_step ? &height_step_trampoline : nullptr;
    query.find_actor = callbacks.find_actor ? &find_actor_trampoline : nullptr;
    query.actor_height = callbacks.actor_height ? &actor_height_trampoline : nullptr;
    query.set_actor_height = callbacks.set_actor_height ? &set_actor_height_trampoline : nullptr;
    query.field_flags = callbacks.field_flags ? &field_flags_trampoline : nullptr;
    return query;
}

} // namespace

unsigned char session_placement_map_cells(const PlacementMapCells* query) {
    if (!query) return 0;
    Placement::MapCellsQuery state{};
    state.pos_x = query->pos_x;
    state.pos_y = query->pos_y;
    state.flag = query->flag;
    state.wanted_code = query->wanted_code;
    state.mask_cells = query->mask_cells;
    state.context = query->context;
    state.cell_code = query->cell_code;
    const auto& rules = placement_rules();
    return rules.test_map_cells(state, rules);
}

int session_test_placement(const PlacementProbe* probe) {
    if (!probe) return 1;
    Bridge callbacks = *probe;
    const auto query = map_query(callbacks);
    const auto& rules = placement_rules();
    return static_cast<int>(rules.test_placement(query, rules));
}
