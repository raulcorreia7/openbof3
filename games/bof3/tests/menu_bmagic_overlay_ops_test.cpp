#include <bof3/domain/bmagic/effect_quad.hpp>
#include <bof3/domain/menu/start_overlay_ops.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::menu_bmagic_overlay_ops;

std::array<bof3::u8, 1024> g_arena{};
bof3::u8* g_cursor = nullptr;
bof3::i32 g_draw_modes = 0;
bof3::i32 g_cell_prims = 0;
bof3::i32 g_gfx_prims = 0;
bof3::i32 g_clut_arg = -1;
bof3::i32 g_open_calls = 0;
bof3::u32 g_se_id = 0u;

void reset_state() {
    g_arena.fill(0u);
    g_cursor = g_arena.data();
    g_draw_modes = 0;
    g_cell_prims = 0;
    g_gfx_prims = 0;
    g_clut_arg = -1;
    g_open_calls = 0;
    g_se_id = 0u;
}

} // namespace

TEST_CASE("menu_bmagic_overlay_ops: textured quad, cursor reset, card highlight, and glyph draw") {
    reset_state();
    std::array<bof3::u8, 0x60> member{};
    member[kPartyMemberArgCountOffset] = 4u;
    member[kPartyMemberTimerOffset] = 3u;
    write_at<bof3::i16>(member.data(), kPartyMemberScreenXOffset, 100);
    write_at<bof3::i16>(member.data(), kPartyMemberScreenYOffset, 80);
    std::array<bof3::u8, 16> scratch{};

    const EffectQuadOps qops{
        .cursor = &g_cursor,
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) { ++g_draw_modes; },
        .set_poly_ft4 = [](void*) {},
        .set_semi_trans = [](void*, bof3::i32) {},
        .cell_add_prim =
            [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 size) {
                ++g_cell_prims;
                g_cursor += size;
            },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32) -> bof3::u16 { return 0x55u; },
        .get_clut = [](bof3::i32, bof3::i32) -> bof3::u16 { return 0x77u; },
        .rcos_fn = [](bof3::i32) { return 4096; },
        .rsin_fn = [](bof3::i32) { return 0; },
    };
    draw_textured_quad(qops, member.data(), scratch.data());
    CHECK(g_draw_modes == 1);
    CHECK(g_cell_prims == 2);
    CHECK(read_at<bof3::i16>(scratch.data(), 0u) == 8);
    CHECK(read_at<bof3::i16>(scratch.data(), 4u) == 24);
    CHECK(g_arena[kPrimSizeDrMode + kPrimRgb0Offset] == 24u);

    bof3::u8 config_select = 0u;
    bof3::u8 sub_step = 2u;
    bof3::u8 cmd_cursor = 7u;
    bof3::u8 party_cursor = 0u;
    const bof3::u8 skills_cursor = 2u;
    menu_start_cursor_reset(
        9u, &config_select, &sub_step, &cmd_cursor, &party_cursor, &skills_cursor,
        [](bof3::i32 clut) { g_clut_arg = clut; }, []() { ++g_open_calls; }, [](bof3::u32 se) { g_se_id = se; });
    CHECK(g_clut_arg == 9);
    CHECK(g_open_calls == 1);
    CHECK(g_se_id == kMenuSeCursor);
    CHECK(config_select == kMenuSelectSkills);
    CHECK(cmd_cursor == 0u);
    CHECK(sub_step == 3u);
    CHECK(party_cursor == 2u);

    std::array<bof3::u8, 20 * kMenuPanelStride> panels{};
    bof3::u8 phase = 0u;
    menu_start_cards_highlight(panels.data(), 1, &phase, [](bof3::i32) -> bof3::u8 { return 3u; });
    CHECK(panels[4 * kMenuPanelStride + kMenuPanelStateOffset] == kMenuPanelIdleIconState);
    CHECK(panels[5 * kMenuPanelStride + kMenuPanelStateOffset] == kMenuPanelSelectedIconState);
    CHECK(panels[9 * kMenuPanelStride + kMenuPanelStateOffset] == kMenuPanelSelectedCardState);
    CHECK(panels[15 * kMenuPanelStride + kMenuPanelStateOffset] == 1u);
    CHECK(panels[17 * kMenuPanelStride + kMenuPanelStateOffset] == 1u);
    CHECK(phase == 1u);

    reset_state();
    const GlyphOps gops{
        .cursor = &g_cursor,
        .set_draw_mode = [](void*, bof3::i32, bof3::i32, bof3::i32, void*) { ++g_draw_modes; },
        .set_poly_ft4 = [](void*) {},
        .gfx_add_prim =
            [](bof3::u32, bof3::i32 size) {
                ++g_gfx_prims;
                g_cursor += size;
            },
        .get_tpage = [](bof3::i32, bof3::i32, bof3::i32, bof3::i32 y) -> bof3::u16 {
            return static_cast<bof3::u16>(y);
        },
        .get_clut = [](bof3::i32 x, bof3::i32) -> bof3::u16 { return static_cast<bof3::u16>(x); },
    };
    std::array<bof3::u8, 4> end_text{kGlyphEnd, 0u, 0u, 0u};
    CHECK(draw_glyph_at(gops, 4, 8, 2u, end_text.data(), 0u, 8u) == end_text.data() + 1);
    CHECK(g_gfx_prims == 1);

    std::array<bof3::u8, 4> ext_text{kGlyphSkip, 5u, kGlyphExtended, 2u};
    CHECK(draw_glyph_at(gops, 4, 8, 3u, ext_text.data(), 0u, 8u) == ext_text.data() + 2);
    CHECK(read_at<bof3::u16>(g_arena.data() + 2 * kPrimSizeDrMode, kPolyFt4TpageOffset) == kFontAltTpageY);
    CHECK(draw_glyph_at(gops, 4, 8, 1u, ext_text.data() + 2, 0u, 8u) == ext_text.data() + 4);
}
