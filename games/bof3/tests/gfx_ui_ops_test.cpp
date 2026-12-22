#include <bof3/domain/ui/cursor_draw.hpp>
#include <bof3/domain/ui/gfx_primitives.hpp>
#include <bof3/domain/ui/panel_box.hpp>
#include <bof3/domain/ui/text_stream.hpp>
#include <bof3/domain/ui/vram_transfer.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::gfx_ui_ops;

std::array<bof3::u8, 4096> g_arena{};
bof3::u8* g_cursor = nullptr;
std::array<bof3::u8*, 4> g_ot{};
bof3::i32 g_cat_calls = 0;
bof3::i32 g_dm_calls = 0;
bof3::i32 g_load_calls = 0;
bof3::i32 g_clear_calls = 0;

void reset_prims() {
    g_arena.fill(0u);
    g_cursor = g_arena.data();
    g_ot.fill(g_arena.data());
    g_cat_calls = 0;
    g_dm_calls = 0;
    g_load_calls = 0;
    g_clear_calls = 0;
}

PrimOps make_ops() {
    return PrimOps{
        .cursor = &g_cursor,
        .arena_end = g_arena.data() + g_arena.size(),
        .ot_heads = g_ot.data(),
        .cat_prim = [](void*, void*) { ++g_cat_calls; },
        .add_draw_mode = [](bof3::i32) { ++g_dm_calls; },
        .add_layer_draw_mode = [](bof3::u32, bof3::i32) { ++g_dm_calls; },
        .set_line_f2 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x40u; },
        .set_line_f4 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x4Cu; },
        .set_poly_f4 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x28u; },
        .set_poly_ft4 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x2Cu; },
        .set_poly_gt4 = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x3Cu; },
        .set_sprt = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x64u; },
        .set_tile = [](void* p) { static_cast<bof3::u8*>(p)[kPrimTagCodeOffset] = 0x60u; },
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, const Rect16*) {},
        .clear_image = [](const Rect16*, bof3::u8, bof3::u8, bof3::u8) { ++g_clear_calls; },
        .load_image = [](const Rect16*, bof3::u32*) { ++g_load_calls; },
    };
}

} // namespace

TEST_CASE("gfx_ui_ops: prim emission, RGB555, LZSS, cursors, glyphs, and text stream") {
    reset_prims();
    const auto ops = make_ops();

    clear_rect(ops, 0, 0, 320, 240);
    CHECK(g_clear_calls == 1);

    draw_line(ops, 10, 20, 30, 40, 12, 34, 56, 1);
    CHECK(g_dm_calls == 1);
    CHECK(g_cat_calls == 1);
    CHECK(g_arena[kPrimTagCodeOffset] == 0x42u);
    CHECK(g_arena[kPrimRgbOffset] == 12u);

    cursor_draw(ops, 50, 60);
    cursor_draw_name(ops, 10, 20, 8, 0);
    cursor_draw_box(ops, 0x08u, 10, 20, 16, 8, 1u);
    message_draw_wait_marker(ops, 0x00u, 10, 20);
    CHECK(g_cat_calls == 4);
    message_draw_wait_marker(ops, 0x20u, 10, 20);
    CHECK(g_cat_calls == 5);

    std::array<bof3::u8, 64> upload{};
    bof3::u8* upload_ptr = upload.data();
    const bof3::u32 packed_rgb[1]{0x001Fu | (0x0003u << 5) | (0x0007u << 10) | (0x0002u << 16)};
    expand_rgb555(ops, &upload_ptr, packed_rgb, Rect16{0, 0, 3, 1});
    CHECK(g_load_calls == 1);
    CHECK(upload[0] == 31u);
    CHECK(upload[1] == 3u);
    CHECK(upload[2] == 7u);
    CHECK(upload[3] == 2u);
    CHECK(upload_ptr == upload.data() + 8);

    std::array<bof3::u8, kLzssRingSize> ring{};
    // 1 literal byte (0xAB), then match copy from ring[494] len=3 -> 4 bytes.
    const std::array<bof3::u8, 12> lzss{0u, 0u, 0u, 0u, 0x01u, 0xABu, 0xEEu, 0x11u, 0u, 0u, 0u, 0u};
    upload_ptr = upload.data();
    decode_lzss(ops, &upload_ptr, ring.data(), reinterpret_cast<const bof3::u32*>(lzss.data()), Rect16{0, 0, 2, 1});
    CHECK(g_load_calls == 2);
    CHECK(upload[0] == 0xABu);
    CHECK(upload[1] == 0xABu);
    CHECK(upload[2] == 0xABu);
    CHECK(upload[3] == 0xABu);

    std::array<bof3::u8, 0x20> msg_phase{};
    write_at<bof3::u16>(msg_phase.data(), kMsgBlockTextX, 10u);
    write_at<bof3::u16>(msg_phase.data(), kMsgBlockTextY, 20u);
    write_at<bof3::u16>(msg_phase.data(), kMsgBlockCueCounter, 4u);
    const std::array<bof3::u8, 8> row_offsets{0u, 1u, 2u, 3u, 0u, 0u, 0u, 0u};
    const bof3::u8 glyph{'A'};
    text_draw_glyph(ops, msg_phase.data(), row_offsets.data(), 2, &glyph);
    CHECK(read_at<bof3::u16>(msg_phase.data(), kMsgBlockTextX) == 14u);

    window_draw_box_outline(ops, 10, 20, 40, 20);
    window_draw_panel_box(ops, 1, 10, 20, 40, 20);
    CHECK(g_cat_calls > 10);

    static bof3::i32 drawn_glyphs = 0;
    drawn_glyphs = 0;
    const std::array<bof3::u8, 6> text{'H', 'i', kStringNewline, '!', kStringEnd, 0u};
    const TextDrawContext tctx{
        .draw_text = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32, const bof3::u8*) { ++drawn_glyphs; },
    };
    const bof3::u8* end = text_draw_at(tctx, 0, 0, text.data());
    CHECK(drawn_glyphs == 3);
    CHECK(end == text.data() + 5);
}
