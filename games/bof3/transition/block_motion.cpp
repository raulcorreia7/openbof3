#include <bof3/field_controls.hpp>
#include <bof3/types.hpp>

#include "session_block_motion.h"
#include "session_field.h"

namespace {
const bof3::BlockMotion& block_policy() {
    return session_field_controls().blocks;
}
} // namespace

extern "C" bof3::i32 session_block_cell_solid(bof3::u32 cell_code) {
    return block_policy().solid(cell_code) ? 1 : 0;
}

extern "C" bof3::i32 session_block_path_blocked(struct BlockPathProbe probe) {
    return block_policy().blocked({probe.x, probe.y, probe.find, probe.signal, probe.solid, probe.height}) ? 1 : 0;
}

extern "C" bof3::u32 session_block_claim(bof3::i32 fixed_x, bof3::i32 fixed_y, struct BlockCellEffects effects) {
    return block_policy().claim(fixed_x, fixed_y, {effects.height_set, effects.cell_get, effects.cell_set});
}

extern "C" void session_block_release(bof3::i32 fixed_x, bof3::i32 fixed_y, bof3::u32 saved,
                                      struct BlockCellEffects effects) {
    block_policy().release(fixed_x, fixed_y, saved, {effects.height_set, effects.cell_get, effects.cell_set});
}

extern "C" struct BlockPush session_block_push(bof3::u32 facing, bof3::i32 offset_x, bof3::i32 offset_y,
                                               bof3::i32 pos_x, bof3::i32 pos_y) {
    const auto push = block_policy().push(facing, offset_x, offset_y, pos_x, pos_y);
    return {push.direction, push.vx, push.vy, push.timer, push.move_x, push.move_y};
}

extern "C" bof3::u32 session_block_push_response(bof3::i32 blocked) {
    return block_policy().push_response(blocked != 0) == bof3::BlockMotion::Response::Shatter ? BLOCK_RESPONSE_SHATTER
                                                                                              : BLOCK_RESPONSE_SLIDE;
}

extern "C" struct BlockSlide session_block_slide(bof3::i32 x, bof3::i32 y, bof3::i32 vx, bof3::i32 vy, bof3::u32 timer,
                                                 bof3::i32 angel_area) {
    const auto slide = block_policy().slide(x, y, vx, vy, timer, angel_area != 0);
    static_assert(static_cast<bof3::i32>(bof3::BlockMotion::FlagAction::None) == BLOCK_FLAG_NONE &&
                  static_cast<bof3::i32>(bof3::BlockMotion::FlagAction::Set) == BLOCK_FLAG_SET &&
                  static_cast<bof3::i32>(bof3::BlockMotion::FlagAction::Clear) == BLOCK_FLAG_CLEAR);
    return {slide.x, slide.y, slide.timer, slide.finished ? 1 : 0, static_cast<bof3::i32>(slide.flag)};
}

extern "C" struct BlockShatter session_block_shatter(bof3::u32 timer) {
    const auto shatter = block_policy().shatter(timer);
    return {shatter.timer, shatter.clear ? 1 : 0};
}

extern "C" struct BlockStart session_block_start(bof3::u32 mode, bof3::u32 param) {
    const auto start = block_policy().start(mode, param);
    return {start.direction,   start.tint_r,      start.tint_g, start.tint_b,
            start.voice_flags, start.scratch_row, start.param,  start.mode};
}
