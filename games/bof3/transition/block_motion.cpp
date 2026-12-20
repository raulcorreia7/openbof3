#include <bof3/field_controls.hpp>

#include "session_block_motion.h"
#include "session_field.h"

namespace {
const bof3::BlockMotion& block_policy() {
    return session_field_controls().blocks;
}
} // namespace

extern "C" int session_block_cell_solid(unsigned cell_code) {
    return block_policy().solid(cell_code) ? 1 : 0;
}

extern "C" int session_block_path_blocked(struct BlockPathProbe probe) {
    return block_policy().blocked({probe.x, probe.y, probe.find, probe.signal, probe.solid, probe.height}) ? 1 : 0;
}

extern "C" unsigned session_block_claim(int fixed_x, int fixed_y, struct BlockCellEffects effects) {
    return block_policy().claim(fixed_x, fixed_y, {effects.height_set, effects.cell_get, effects.cell_set});
}

extern "C" void session_block_release(int fixed_x, int fixed_y, unsigned saved, struct BlockCellEffects effects) {
    block_policy().release(fixed_x, fixed_y, saved, {effects.height_set, effects.cell_get, effects.cell_set});
}

extern "C" struct BlockPush session_block_push(unsigned facing, int offset_x, int offset_y, int pos_x, int pos_y) {
    const auto push = block_policy().push(facing, offset_x, offset_y, pos_x, pos_y);
    return {push.direction, push.vx, push.vy, push.timer, push.move_x, push.move_y};
}

extern "C" unsigned session_block_push_response(int blocked) {
    return block_policy().push_response(blocked != 0) == bof3::BlockMotion::Response::Shatter ? BLOCK_RESPONSE_SHATTER
                                                                                              : BLOCK_RESPONSE_SLIDE;
}

extern "C" struct BlockSlide session_block_slide(int x, int y, int vx, int vy, unsigned timer, int angel_area) {
    const auto slide = block_policy().slide(x, y, vx, vy, timer, angel_area != 0);
    static_assert(static_cast<int>(bof3::BlockMotion::FlagAction::None) == BLOCK_FLAG_NONE &&
                  static_cast<int>(bof3::BlockMotion::FlagAction::Set) == BLOCK_FLAG_SET &&
                  static_cast<int>(bof3::BlockMotion::FlagAction::Clear) == BLOCK_FLAG_CLEAR);
    return {slide.x, slide.y, slide.timer, slide.finished ? 1 : 0, static_cast<int>(slide.flag)};
}

extern "C" struct BlockShatter session_block_shatter(unsigned timer) {
    const auto shatter = block_policy().shatter(timer);
    return {shatter.timer, shatter.clear ? 1 : 0};
}

extern "C" struct BlockStart session_block_start(unsigned mode, unsigned param) {
    const auto start = block_policy().start(mode, param);
    return {start.direction,   start.tint_r,      start.tint_g, start.tint_b,
            start.voice_flags, start.scratch_row, start.param,  start.mode};
}
