#include <bof3/domain/ui/choice_panel.hpp>
#include <bof3/domain/ui/message_lifecycle.hpp>
#include <bof3/domain/ui/palette.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain::ui;

std::array<bof3::u8, 0x8000> g_fake_arena{};
std::array<bof3::u8, 0x8000> g_fake_work{};
bof3::i32 g_start_req_calls = 0;
bof3::i32 g_load_image_calls = 0;
bof3::i16 g_marker_x = 0;
bof3::i16 g_marker_y = 0;
bof3::u16 g_cursor_x = 0;
bof3::u16 g_cursor_y = 0;

void* fake_host_ptr(bof3::u32 addr) {
    return addr == kAreaPaletteArenaAddr ? g_fake_arena.data() : g_fake_work.data();
}

void reset_state() {
    g_fake_arena.fill(0u);
    g_fake_work.fill(0u);
    g_start_req_calls = 0;
    g_load_image_calls = 0;
    g_marker_x = 0;
    g_marker_y = 0;
    g_cursor_x = 0;
    g_cursor_y = 0;
}

} // namespace

TEST_CASE("domain::ui: choice cursor, wait marker, phase end, layout, and answers") {
    reset_state();
    CHECK(kPanelTaskStride == 0x28u);
    CHECK(kPaletteFadeStride == 0x10u);
    CHECK(kPaletteAnimStride == 0x20u);

    std::array<bof3::u8, 0x50> msg{};
    std::array<bof3::u8, 2 * kPanelTaskStride> panels{};
    write_at<bof3::i8>(msg.data(), kMsgWinLastRowOffset, 2);
    write_at<bof3::i8>(msg.data(), kMsgWinSelectionOffset, 0);
    scroll_message_choice(msg.data(), kPadUp | 0x01u, 0x01u, [](bof3::u16 p) { return static_cast<bof3::i32>(p); });
    CHECK(read_at<bof3::u8>(msg.data(), kMsgStepOffset) == 1u);
    CHECK(read_at<bof3::i8>(msg.data(), kMsgWinSelectionOffset) == 2);

    update_choice_input(msg.data(), panels.data(), 0x02u, 0x02u, 0x01u, [](bof3::u16) { return 0; });
    CHECK(read_at<bof3::u8>(panels.data() + kPanelTaskStride, kPanelStateOffset) == 3u);
    CHECK(read_at<bof3::u8>(panels.data(), kPanelStateOffset) == 1u);
    CHECK(read_at<bof3::u8>(msg.data(), kMsgStepOffset) == 2u);

    write_at<bof3::i16>(msg.data(), kMsgOriginXOffset, 50);
    write_at<bof3::i16>(msg.data(), kMsgTextYOffset, 20);
    write_at<bof3::u8>(msg.data(), kMsgCueCounterOffset, 4u);
    const bof3::u8 owners[1]{12u};
    wait_message_input(msg.data(), 0x10u, owners, [](bof3::i16 x, bof3::i16 y) {
        g_marker_x = x;
        g_marker_y = y;
    });
    CHECK(g_marker_x == 42);
    CHECK(g_marker_y == 36);
    CHECK(read_at<bof3::u8>(msg.data(), kMsgStepOffset) == 3u);

    write_at<bof3::u8>(msg.data(), kMsgStateOffset, static_cast<bof3::u8>(MessageStateKind::Choice));
    write_at<bof3::u8>(msg.data(), kMsgCountOffset, 0u);
    write_at<bof3::u8>(msg.data(), kMsgPhaseOffset, 6u);
    advance_message_phase_end(msg.data(), []() { ++g_start_req_calls; });
    CHECK(g_start_req_calls == 1);

    const std::array<bof3::u8, 8> text{0x41u, 0x01u, 0x42u, 0x00u, 0x05u, 0x02u, 0x00u};
    write_at<const bof3::u8*>(msg.data(), kMsgCursorOffset, text.data());
    write_at<bof3::i8>(msg.data(), kMsgWinLastRowOffset, 1);
    layout_choice_panel(msg.data(), panels.data());
    CHECK(read_at<bof3::u8>(panels.data(), kPanelBoxWOffset) == 220u);
    CHECK(read_at<bof3::u8>(panels.data(), kPanelBoxHOffset) == 49u);
    CHECK(msg[kMsgChoiceRowYOffset] == 104u);
    CHECK(msg[kMsgChoiceRowYOffset + 1u] == 132u);

    write_at<bof3::i8>(msg.data(), kMsgWinSelectionOffset, 1);
    draw_choice_cursor(msg.data(), panels.data(), [](bof3::u16 x, bof3::u16 y, bof3::i32) {
        g_cursor_x = x;
        g_cursor_y = y;
    });
    CHECK(g_cursor_y == 132u);

    const std::array<bof3::u16, 4> answers{100u, 101u, 200u, 201u};
    bof3::i8 yes_no = -1;
    set_yes_no_answer(msg.data(), answers.data(), &yes_no);
    CHECK(read_at<bof3::u16>(msg.data(), kMsgRequestOffset) == 101u);
    CHECK(yes_no == 0);
    bof3::u8 vars[4]{};
    set_delayed_answer(msg.data(), answers.data(), vars, 2u, 0x1Eu, 0x28u);
    CHECK(read_at<bof3::u16>(msg.data(), kMsgRequestOffset) == 201u);
    CHECK(vars[0] == 0x28u);
}

TEST_CASE("domain::ui: palette copy, upload, reset, and fade slot lifecycle") {
    reset_state();
    bof3::u8 pending = 0u;
    g_fake_arena[2u * kAreaPaletteRowBytes] = 0xABu;
    copy_palette_row(2, pending, &fake_host_ptr);
    CHECK(pending == 1u);
    CHECK(g_fake_work[2u * kAreaPaletteRowBytes] == 0xABu);

    upload_palette(pending, &fake_host_ptr, [](void*, bof3::u32*) { ++g_load_image_calls; });
    CHECK(g_load_image_calls == 1);
    CHECK(pending == 0u);

    g_fake_arena[(kAreaPaletteRows - 1u) * kAreaPaletteRowBytes] = 0xCDu;
    reset_palette_arena(&fake_host_ptr);
    CHECK(g_fake_arena[(kAreaPaletteRows - 1u) * kAreaPaletteRowBytes] == 0u);
    CHECK(g_fake_work[2u * kAreaPaletteRowBytes] == 0xABu);

    std::array<bof3::u8, kPaletteFadeCount * kPaletteFadeStride> fades{};
    std::array<bof3::u8, kPaletteMapRows * kPaletteMapCols> cells{};
    reset_palette_fades(fades.data(), cells.data());
    CHECK(cells[0] == 0xFFu);

    std::array<bof3::u8, 0x40> owner{};
    owner[kPaletteOwnerTypeOffset] = static_cast<bof3::u8>(PaletteType::Cell);
    owner[kPaletteOwnerSavedByteOffset] = 0x77u;
    const bof3::i32 slot = allocate_palette_fade(fades.data(), owner.data(), -4, -8, 0, 0,
                                                 [](bof3::u8, bof3::u8, bof3::u8) { return bof3::u8{3u}; });
    CHECK(slot == 0);
    CHECK(read_at<bof3::u8>(fades.data(), kPaletteFadeFlagsOffset) == 0xC1u);

    owner[kPaletteOwnerSavedByteOffset] = 0x11u;
    free_palette_fade_by_target(fades.data(), owner.data(), [](bof3::u8, bof3::u8, bof3::u8) { return bof3::u8{0u}; });
    CHECK(read_at<bof3::u8>(fades.data(), kPaletteFadeFlagsOffset) == 0u);
    CHECK(owner[kPaletteOwnerSavedByteOffset] == 0x77u);
}
