#pragma once

#include <bof3/story_bindings.hpp>

#include "session_woods.h"

namespace bof3::transition {

inline WoodsHit dispatch_woods(const StoryBindings& controls, WoodsInput input) {
    std::uint64_t flags = 0;
    for (unsigned i = 0; i < sizeof(flags); ++i) {
        flags |= static_cast<std::uint64_t>(input.flags[i]) << (8 * i);
    }
    const auto hit = controls.woods_hit(*controls.woods, {input.area, input.x, input.y, input.facing, flags});
    return {hit.scene,       hit.sub_step,          hit.warp_area,   hit.warp_x,        hit.warp_y,
            hit.warp_facing, hit.set_flag,          hit.blocks_step, hit.script_active, hit.request,
            hit.signal,      hit.preserve_sub_step, hit.door_sound,  hit.switch_entry};
}

} // namespace bof3::transition
