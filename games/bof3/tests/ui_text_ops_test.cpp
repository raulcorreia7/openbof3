#include <bof3/ui_text_ops.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using bof3::i16;
using bof3::i32;
using bof3::u16;
using bof3::u32;
using bof3::u8;
using namespace bof3::ui_text_ops;

std::array<u8, 0x80> g_prim_buf{};
u8* g_prim_cursor = g_prim_buf.data();
int g_last_layer = -1;
int g_last_size = -1;
int g_last_tpage = -1;

GfxCallbacks test_gfx() noexcept {
    return GfxCallbacks{
        .prim_cursor = &g_prim_cursor,
        .set_sprt = [](void*) {},
        .set_poly_ft4 = [](void*) {},
        .set_semi_trans = [](void*, i32 abe) { CHECK(abe == 0); },
        .set_draw_mode = [](void*, i32, i32, i32 tpage, void*) { g_last_tpage = tpage; },
        .get_tpage = [](i32, i32, i32 x, i32 y) -> u16 { return static_cast<u16>((x >> 6) | (y >> 4)); },
        .add_prim =
            [](i32 layer, i32 size) {
                g_last_layer = layer;
                g_last_size = size;
            },
    };
}

TEST_CASE("ui_text_ops mode_set, mode_set_wait and mode_dispatch_local") {
    static int registered_slot = -1;
    static int dispatched = -1;
    static int waits = 0;
    static std::array<u8, 0x200> threads{};
    threads.fill(0u);
    registered_slot = -1;
    dispatched = -1;
    waits = 0;

    write_u16(threads.data() + kSysThread2StateOffset, 1u);
    mode_set(threads.data(), 0x105u, [](u32 slot, CallbackFn) { registered_slot = static_cast<int>(slot); }, []() {});
    CHECK(registered_slot == -1);

    write_u16(threads.data() + kSysThread2StateOffset, 0u);
    mode_set(threads.data(), 0x105u, [](u32 slot, CallbackFn) { registered_slot = static_cast<int>(slot); }, []() {});
    CHECK(registered_slot == 2);
    CHECK(read_u16(threads.data() + kSysThread2ModeOffset) == 5u);

    mode_set_wait(
        threads.data(), 3u, [](u32, CallbackFn) { write_u16(threads.data() + kSysThread2StateOffset, 2u); }, []() {},
        [](u32 frames) {
            CHECK(frames == 1u);
            ++waits;
            write_u16(threads.data() + kSysThread2StateOffset, 0u);
        });
    CHECK(waits == 1);
    CHECK(read_u16(threads.data() + kSysThread2ModeOffset) == 3u);

    std::array<CallbackFn, kUIModeLocalCount> table{};
    table[3] = []() { dispatched = 3; };
    mode_dispatch_local(table, threads.data());
    CHECK(dispatched == 3);
}

TEST_CASE("ui_text_ops sprite_get_rect, sprite_draw and sprite_draw_run") {
    static std::array<UvRect, 4> rects_832{UvRect{1, 2, 8, 9}, UvRect{10, 20, 16, 12}};
    static std::array<UvRect, 4> rects_896{UvRect{3, 4, 7, 6}, UvRect{30, 40, 14, 10}};
    g_prim_buf.fill(0u);
    g_prim_cursor = g_prim_buf.data();

    CHECK(sprite_get_rect(rects_832.data(), rects_896.data(), 1u, 1u) == &rects_832[1]);
    CHECK(sprite_get_rect(rects_832.data(), rects_896.data(), 1u, 0u) == &rects_896[1]);

    sprite_draw(
        12, 34, 1u, 0x01u, [](u8 id, u8 f) { return sprite_get_rect(rects_832.data(), rects_896.data(), id, f); },
        test_gfx());
    CHECK(g_last_layer == kGfxLayerUi);
    CHECK(g_last_size == kSizeSprt);
    CHECK(g_prim_buf[kPrimU0Offset] == 10u);
    CHECK(g_prim_buf[kPrimV0Offset] == 20u);
    CHECK(read_u16(g_prim_buf.data() + kPrimClutOffset) == kSpriteClutDefault);

    sprite_draw(
        5, 6, 0u, 0x02u, [](u8 id, u8 f) { return sprite_get_rect(rects_832.data(), rects_896.data(), id, f); },
        test_gfx());
    CHECK(read_u16(g_prim_buf.data() + kPrimClutOffset) == kSpriteClutAlt);

    static int draw_calls = 0;
    draw_calls = 0;
    const std::array<SpriteRunPart, 3> run{
        SpriteRunPart{.dx = -1, .dy = 2, .sprite_id = 0u},
        SpriteRunPart{.dx = 3, .dy = 0, .sprite_id = 1u},
        SpriteRunPart{.dx = 0, .dy = 0, .sprite_id = kSpriteRunEnd},
    };
    sprite_draw_run(100, 50, run.data(), 0x01u, test_gfx(), [](i16 x, i16 y, u8 id, u8 f) {
        if (draw_calls == 0) {
            CHECK(x == 92);
            CHECK(y == 66);
            CHECK(id == 0u);
        } else {
            CHECK(x == 124);
            CHECK(y == 50);
            CHECK(id == 1u);
        }
        CHECK(f == 0x01u);
        ++draw_calls;
    });
    CHECK(draw_calls == 2);
    CHECK(g_last_tpage == ((kSpriteTPageX832 >> 6) | (kSpriteTPageY >> 4)));
}

TEST_CASE("ui_text_ops icon_draw_cell handles all three atlas ranges") {
    std::array<u8, kIconCount> columns{};
    columns[2] = 0xFFu;
    columns[14] = 0x15u;
    columns[20] = 0x03u;

    g_prim_buf.fill(0u);
    g_prim_cursor = g_prim_buf.data();
    icon_draw_cell(columns, 2u, 10u, 20u, 12u, 14u, 0x80u, test_gfx());
    CHECK(g_last_layer == kGfxLayerUi);
    CHECK(g_last_size == kSizePolyFt4);
    CHECK(g_last_tpage == kIconFontTPage);
    CHECK(g_prim_buf[kPrimU0Offset] == static_cast<u8>(0x38u + 32u));
    CHECK(g_prim_buf[kPrimV0Offset] == 0xE8u);
    CHECK(read_u16(g_prim_buf.data() + kPolyTPageOffset) == kIconFontTPage);
    CHECK(read_u16(g_prim_buf.data() + kPrimClutOffset) == static_cast<u16>(kIconClutBase | 0x3Fu));

    icon_draw_cell(columns, 14u, 4u, 8u, 16u, 16u, 0x60u, test_gfx());
    CHECK(g_last_tpage == kIconAltTPage);
    CHECK(g_prim_buf[kPrimU0Offset] == static_cast<u8>(0x78u + 32u));
    CHECK(g_prim_buf[kPrimV0Offset] == 0xD0u);
    CHECK(read_u16(g_prim_buf.data() + kPrimClutOffset) == static_cast<u16>(kIconClutBase | 0x15u));

    icon_draw_cell(columns, 20u, 0u, 0u, 15u, 15u, 0x40u, test_gfx());
    CHECK(g_prim_buf[kPrimU0Offset] == 0xA8u);
    CHECK(g_prim_buf[kPrimV0Offset] == 0xF0u);
    CHECK(g_prim_buf[kPolyU1Offset] == static_cast<u8>(0xA8u + 15u));
    CHECK(g_prim_buf[kPolyV2Offset] == static_cast<u8>(0xF0u + 15u));
}

} // namespace
