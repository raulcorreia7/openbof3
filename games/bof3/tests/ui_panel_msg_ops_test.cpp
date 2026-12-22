#include <bof3/domain/ui/choice_motion.hpp>
#include <bof3/domain/ui/item_list_panel.hpp>
#include <bof3/domain/ui/message_script_draw.hpp>
#include <bof3/domain/ui/message_script_run.hpp>
#include <bof3/domain/ui/panel_motion.hpp>
#include <bof3/domain/ui/window_primitives.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::ui;

std::array<bof3::u8, 4096> g_arena{};
bof3::u8* g_cursor = nullptr;
std::array<bof3::u8*, 4> g_ot{};
bof3::i32 g_cat_calls = 0;

PrimOps make_ops() {
    g_arena.fill(0u);
    g_cursor = g_arena.data();
    g_ot.fill(g_arena.data());
    g_cat_calls = 0;
    return PrimOps{
        .cursor = &g_cursor,
        .arena_end = g_arena.data() + g_arena.size(),
        .ot_heads = g_ot.data(),
        .cat_prim = [](void*, void*) { ++g_cat_calls; },
        .add_draw_mode = [](bof3::i32) {},
        .add_layer_draw_mode = nullptr,
        .set_line_f2 = [](void*) {},
        .set_line_f4 = [](void*) {},
        .set_poly_f4 = [](void*) {},
        .set_poly_ft4 = [](void*) {},
        .set_poly_gt4 = [](void*) {},
        .set_sprt = [](void*) {},
        .set_tile = [](void*) {},
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, const Rect16*) {},
        .clear_image = nullptr,
        .load_image = nullptr,
    };
}

} // namespace

TEST_CASE("domain::ui: choice anim, message scripts, panels, windows, and scrollbar") {
    std::array<bof3::u8, 0x48> msg{};
    bof3::u16 channel = 0u;
    msg[kMsgChoiceModeOffset] = 2u;
    write_at<bof3::u16>(msg.data(), kMsgChoiceTimerOffset, 0u);
    update_choice_ramp(msg.data(), &channel);
    CHECK((read_at<bof3::u16>(msg.data(), kMsgFlagsOffset) & kFlagRequestPending) != 0u);
    CHECK(msg[kMsgChoiceStepOffset] == 1u);

    write_at<bof3::u16>(msg.data(), kMsgChoiceTimerOffset, 0u);
    write_at<bof3::i16>(msg.data(), kMsgCueCounterOffset, 1);
    step_choice_ramp(msg.data(), &channel);
    CHECK(msg[kMsgChoiceModeOffset] == 0u);
    CHECK(read_at<bof3::i16>(msg.data(), kMsgCueCounterOffset) == 0);

    bof3::i8 bob = -3;
    bof3::u8 blink = 0u;
    msg[kMsgChoiceStepOffset] = 0u;
    step_choice_bob(msg.data(), &bob, &blink);
    CHECK(msg[kMsgChoiceStepOffset] == 1u);

    write_at<bof3::i16>(msg.data(), kMsgCueCounterOffset, 2);
    write_at<bof3::u16>(msg.data(), kMsgChoiceTimerOffset, 0x100u);
    msg[kMsgChoiceStepOffset] = 0u;
    update_choice_shift(msg.data(), &blink);
    CHECK(read_at<bof3::i16>(msg.data(), kMsgCueCounterOffset) == 0x20);
    CHECK(msg[kMsgChoiceStepOffset] == 1u);

    msg.fill(0u);
    const std::array<bof3::u8, 4> script{'A', 'B', 0x00u, 0u};
    write_at<const bof3::u8*>(msg.data(), kMsgEntryOffset, script.data());
    write_at<const bof3::u8*>(msg.data(), kMsgCursorOffset, script.data());
    write_at<bof3::u16>(msg.data(), kMsgOriginXOffset, 12u);
    write_at<bof3::u16>(msg.data(), kMsgOriginYOffset, 24u);
    msg[kMsgIndexOffset] = 2u;
    static bof3::i32 draw_count = 0;
    draw_count = 0;
    const std::array<bof3::u8, 4> delays{0u, 2u, 4u, 6u};
    const MessageDrawContext draw_ctx{
        .msg = msg.data(),
        .draw_text = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32, const bof3::u8*) { ++draw_count; },
    };
    draw_message_script(draw_ctx);
    CHECK(draw_count == 2);
    CHECK(read_at<bof3::u16>(msg.data(), kMsgTextXOffset) == 28u);

    const MessageRunContext run_ctx{
        .msg = msg.data(),
        .speed_delays = delays.data(),
    };
    run_message_script(run_ctx);
    CHECK(msg[kMsgStateOffset] == static_cast<bof3::u8>(MessageStateKind::WaitTimer));
    CHECK(msg[kMsgCountOffset] == 2u);
    CHECK(msg[kMsgIndexOffset] == 3u);

    std::array<bof3::u8, 0x28> panel{};
    panel[kPanelStateOffset] = 1u;
    write_at<bof3::i16>(panel.data(), kPanelPosXOffset, 300);
    advance_panel_coord(panel.data(), kPanelPosXOffset, kPanelStepX, kScreenWidth);
    CHECK(read_at<bof3::i16>(panel.data(), kPanelPosXOffset) == kScreenWidth);
    CHECK(panel[kPanelStateOffset] == 0u);

    panel[kPanelStateOffset] = 1u;
    write_at<bof3::i16>(panel.data(), kPanelPosXOffset, 160);
    slide_panel_left(panel.data());
    CHECK(read_at<bof3::i16>(panel.data(), kPanelPosXOffset) == kPanelLeftClamp);
    CHECK(panel[kPanelStateOffset] == 0u);

    const auto ops = make_ops();
    draw_window(ops, 10u, 20u, 100u, 40u, 2, 1u);
    draw_ui_glyph(ops, [](void*) {}, 10, 20, 8, 0);
    draw_ui_icon(ops, [](void*) {}, 10, 20, 3, 1);
    draw_window_frame(ops, 0x7FFFu, 0, 0, 40, 20, 0);
    draw_window_outline(ops, 0x7FFFu, 0, 0, 40, 20, 0xF1);
    const std::array<bof3::u8, 4> marks{1u, 0u, 1u, 0u};
    draw_list_scrollbar(ops, marks.data(), 1u, 10, 20, 2u, 4u, 64u);
    CHECK(g_cat_calls > 15);
}
